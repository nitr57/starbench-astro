<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Annotation data

Annotation draws objects of the sky into a plate-solved picture. This page describes the code that
fetches, reads and joins the catalogues it uses, and the two scripts that make its letters and colours.
How the picture is laid out is on [Annotation layout](../methods/annotation-layout.md) and
[Poster labelling](../methods/poster-labelling.md); the step itself is on
[Annotation](../processes/annotate.md). For licences see [Licensing](../licensing.md) and
[Distribution review of bundled data](../data-licences.md).

## Files

The public interface is `engine/include/starbench/annotation.h`. The code is in
`engine/src/annotation/`:

| File | What it holds |
|---|---|
| `object_catalogue.cpp` | the four files of the catalogue, download, installation, opening, the lists for a field |
| `catalogue_sets.cpp` | the optional sets: their files, their readers, `cross_identify` |
| `sky_frames.cpp` | older and galactic positions brought to J2000 |
| `constellations.cpp` | boundaries and figure lines |
| `object_list.cpp` | the kinds of object and the list of objects as text |
| `text_numbers.h` | numbers in these texts |
| `glyph_table.cpp` | the letters, written by `make_glyph_table.py` |
| `text.cpp`, `raster.cpp` | lines of text as outlines; filling, strokes, halos |
| `scene.cpp` | the picture: markers, labels, grid, caption, Poster and Chart |
| `check_colours.py` | computes and checks the colours of `scene.cpp` |

`engine/src/processes/annotate.cpp` is the process. In the program,
`app/src/object_catalogue_panel.cpp` asks the user, starts the download and fills in the lists.

## Objects

A `SkyObject` has a kind, a designation, further designations, a common name, a position in degrees
(ICRS), two axes in arcminutes, a position angle, a magnitude and a constellation. There are 13 kinds
(`SkyObjectKind`). As text, an object is one line of eleven fields separated by `|`
(`write_sky_object_list`, `read_sky_object_list`). Numbers are written in the C locale. A mistake becomes a
`SkyObjectListError` with its line and offset, and the form marks the place.

The catalogue is read from four files that are downloaded, never shipped: OpenNGC's `NGC.csv` and
`addendum.csv` (by the names of their header columns; `Dup`, `NonEx` and `Nova` rows left out,
single and double stars only with a Messier number or a name; designations normalised to "NGC 224",
"IC 434", "M 31", "C 30"; common names without a leading "the" and with Greek letters for the Bayer
abbreviations; five entries corrected by a table that gives each reason), `IAU-CSN.txt` (by its
tokens read back from the date column, so that names with spaces stay whole) and `ybsc5.gz` (fixed
columns; Bayer letters in Greek with the index raised, Flamsteed numbers; the IAU's name joins the
star of its HR number).

Each file is pinned by length and SHA-256 (`object_catalogue_files`); `download_object_catalogue`
fetches the missing ones through an `HttpTransport` (`get_part`), refuses one that differs and
stores each atomically; `install_object_catalogue_files` recognises files given by hand by their
checksum. `open_object_catalogue` reads a complete folder once and keeps it while the files' times
and sizes stay; its error says how to download.

The folder is `objects` beside the cache of the star catalogue. `STARBENCH_OBJECT_CATALOGUE` or
`set_object_catalogue_folder` names another one. The checksum of a file is computed once and remembered
while its size and time stay the same (`file_matches`).

## Optional sets

- **Optional sets** (`catalogue_sets.*`, `sky_frames.*`). Further catalogues, each a set of files
  of VizieR (CDS, Strasbourg) fetched from its mirror at `vizier.cfa.harvard.edu` with the same
  pins, atomic storing and checksums of hand-given files as the catalogue, each with its ReadMe
  (`object_catalogue_sets`): Sharpless VII/20, van den Bergh VII/21, Barnard VII/220A, Lynds
  VII/9 (bright) and VII/7A (dark), the Strasbourg-ESO planetary nebulae V/84, Arp VII/192,
  Hickson VII/213, UGC VII/26D and Abell VII/110A; `constellations` (VI/49) holds the boundaries,
  no objects, and `constellation_lines` the figure lines (below), no objects either. Each table is
  read by the byte columns its ReadMe gives.

| Set | Reader | Kind | Position in the table | Size | Precision |
|---|---|---|---|---|---|
| `sharpless` | `read_sharpless` | emission nebula | B1950 | diameter | 0.5′ |
| `vdb` | `read_vdb` | reflection nebula | of its star, else galactic | twice the larger radius, or the only one given | 4′ |
| `barnard` | `read_barnard` | dark nebula | B1875 | diameter | 1′ |
| `lbn` | `read_lbn` | nebula of unknown kind | galactic | two axes | 1′ |
| `ldn` | `read_ldn` | dark nebula | galactic | circle of the area | 1′ |
| `sepn` | `read_sepn` | planetary nebula | B1950 | from the table of diameters | 0.5′ |
| `arp` | `read_arp` | galaxy | J2000 | two axes | 0.5′ |
| `hickson` | `read_hickson` | galaxy group | B1950 | diameter | 0.5′ |
| `ugc` | `read_ugc` | galaxy | B1950 | two axes, blue print before red | 1′ |
| `abell` | `read_abell` | galaxy group | B1950 | 3.4′ / z, at most 180′ | 1′ |

The order of the table is the order in which the sets join the catalogue. Two readers need more than their
own line:

- `read_vdb` takes the J2000 position of the star that lights the nebula from the Bright Star Catalogue, by
  its HD number. Without that star it takes the galactic position.
- `read_abell` takes the redshift z of the cluster. The size is the Abell radius, 1.7/z arcminutes
  [S7], as a diameter of at most three degrees. A cluster without a redshift gets the median of its
  distance class, the upper one of two middle values, and no size if the class has no redshift.

### Older positions

`from_besselian` precesses a position of B1875 or B1950 to J2000 with the angles of the IAU 1976 model
[S1], in the form of [S2]. The elliptic terms of aberration, at most 0.34″, and the correction of the
equinox, about 0.5″, are left out: together they are under an arcsecond, and the precision taken for a
set is 0.5′ or more (`set_precision`). `from_galactic` turns galactic positions into ICRS with the matrix
of the Hipparcos catalogue [S3].

### One object in several catalogues

`cross_identify` joins the sets one after the other to the objects read so far. An entry is an object that is
already there if one of these holds, tried in this order:

1. They share a designation, and their sizes differ by less than a factor of 3. Arp's numbers do not count,
   since one number names all galaxies of a group.
2. They are of the same family, their sizes differ by less than a factor of 2.5, and their distance is within
   the precision of the set or a quarter of the smaller size, whichever is larger. The nearest one is taken.

The families are bright nebulae, dark nebulae, galaxies, groups of galaxies, and planetary nebulae. An
unknown size agrees with every size.

The object keeps its designation, gets the new one as a further designation, and takes the size and magnitude
it lacks. The position angle comes with the size. An entry without a match becomes a new object, placed before
the stars. A label therefore shows Messier's number first, then NGC and IC, then the sets in their order.

## The process and its window

The process is `annotate` (`engine/src/processes/annotate.cpp`).

`compute` reads the solution from the header; without one it draws nothing and says why. Without
objects in the parameter it opens the catalogue with the sets that `catalogues` names, and says how
to get one that is missing; the same for the boundaries when borders or names are drawn. A picture
whose median brightness is below 0.02 is taken as linear, with a caution. Figure lines drawn come
from `figures`, or, where it is empty, from the stored set; without the set the picture is drawn
without them and a caution says what to fetch and where (the menu Catalogues, `starbench-cli objects
download --set constellation_lines`,
`starbench.download_object_catalogue(sets=["constellation_lines"])`); the step never fails for them.
The program (`app/src/object_catalogue_panel.*`) settles the objects of the field into the parameter
when `annotate` is applied or becomes an adjustment layer (`with_field_objects`), and the boundaries
of the constellations into `constellations`, and the figure lines into `figures`, so that a project
draws the same without the catalogue.

Its window has a panel that shows the catalogue's state, asks before a download (naming each file,
server, size and licence) and runs it on a thread of the pool, and a menu Catalogues that ticks the
further catalogues into `catalogues` one by one, fetching one first, after the same question, where
it is not stored. `starbench-cli objects` and `starbench.download_object_catalogue()` do the same;
all three share the folder `objects` beside the star catalogue's cache (`STARBENCH_OBJECT_CATALOGUE`
names another).

## What a layer keeps

An adjustment layer must draw the same picture without the catalogue. It therefore keeps what it needs as
text in its parameters:

| Parameter | Function | Content |
|---|---|---|
| `objects` | `field_object_list` | the objects of the field |
| `constellations` | `field_constellation_list` | the outlines near the field |
| `figures` | `field_figure_list` | the figure lines near the field |

Each takes what lies within 1.25 times the radius of the field plus 0.05 degrees, so that a crop or a
rotation still finds its objects. `outlines_near` also takes an outline that comes within one more
degree, or that holds the centre of the field. A text has at most 32000 bytes. If the objects take more,
those with a common name or a Messier or Caldwell number are kept first, then the larger ones, with stars
by their brightness. The other two functions narrow the radius instead. A field that no line reaches
keeps `figure_list_none`, so that the parameter is not empty and the file is not read again.

`field_object_list` writes the sets it used in a header line ("# catalogues: sharpless, ldn"), which
`object_list_sets` reads, so that a layer whose kept objects come from other sets than its parameter
`catalogues` names is settled again. The credit line names a set where an object in the picture
carries one of its designations (`set_designation_prefix`, such as "Sh 2-").

- **Constellations** (`constellations.*`). The boundaries of VI/49 (`bound_18.dat`, after Delporte
  1930): corners at the equinox of B1875 by constellation, each edge a meridian or a parallel of
  1875.

The text of `constellations` has one outline per line: the abbreviation and the corners, in hours and
degrees at B1875. `outline_contains` tests a position at B1875 by counting the parallel edges north of it.
For the outline that holds the pole, Ursa Minor, the count is the other way round. `border_edges` splits
an edge where another outline has a corner and gives each edge once. It places points along the edge at B1875
and precesses each, so that a parallel of 1875 is drawn as the arc it is on the sky.

- **Figure lines** (`constellations.*`, the set `constellation_lines` of `catalogue_sets.cpp`). The
  stick figures of the constellations are those of the IAU's constellation charts, made with Sky &
  Telescope (R. Sinnott and R. Fienberg; the figures by A. MacRobert after H. A. Rey) and published
  by the IAU under CC BY 4.0, as d3-celestial (O. Frohn, BSD-3-Clause) gives them in
  `data/constellations.lines.json`: GeoJSON, a feature per constellation with its IAU abbreviation
  as `id`, a `MultiLineString` of the stars each line joins (longitude for right ascension, from
  -180 to 180 degrees, so that 12h to 24h stand below zero; latitude for declination; J2000, as the
  file's readme states), and a `rank` that is not used. Serpens comes as two features, its head and
  its tail, which are read as one figure of two lines; no other constellation is in parts. The file
  is fetched from the release tag v0.7.32 at `raw.githubusercontent.com`, with the data readme and
  the licence of the repository, pinned by length and SHA-256 like every set, and never compiled in.

`read_constellation_lines` brings longitudes below zero to 0 to 360 degrees. It refuses a file that is not
JSON, has no features or no figure, names no constellation, or has a feature without lines, a line of fewer
than two stars, or a star that is not a longitude and a latitude. The error names the feature. The text of
`figures` has one line per row: the abbreviation and the stars, in hours and degrees.
`figures_near` chooses the lines by their distance on the sphere (`arc_distance`), so that lines across
right ascension 0 or over a pole are found like any other.

## Letters

- **Letters** (`glyph_table.cpp`, `text.*`). The outlines, advances and kerning of the characters
  Annotation uses, from Inter Regular and Medium and Noto Serif Italic (OFL-1.1), generated by
  `make_glyph_table.py` from the font files, whose checksums it checks; the table carries a
  checksum that a test recomputes.

To write the table again, run this at the top of the repository, with fontTools installed:

```text
python3 -I engine/src/annotation/make_glyph_table.py NotoSerif-Italic.ttf --output engine/src/annotation/glyph_table.cpp
```

The script needs the exact font files: it stops if a SHA-256 differs from the one in `FACES`. To draw a new
character, add it to `CHARACTERS`. The build does not run the script.

`lay_out` turns a line of text into contours in pixels. A face without a character takes it from Noto
Serif Italic, then from Inter (`glyph_for`), so Greek letters come from Noto Serif. Curves are flattened
to 0.05 pixels, and two capitals get 0.06 em more space between them. A table is used instead of a font
library: there is no library to build, and the letters are the same on every platform.

`fill` computes the coverage of a pixel exactly along x and on 16 lines along y, with the non-zero rule.
`grown` makes a halo with a distance transform [S4]. All halos are painted at once under all lines and
letters, so that a halo never covers a line.

## Colours

`check_colours.py` computes the colours that `kind_colour` and `chart_colour` in `scene.cpp` hold, and prints
their contrasts. It writes no file; carry a changed colour over by hand. Run it with
`python3 -I engine/src/annotation/check_colours.py`.

The measure is the contrast of [S5] between a colour and a bright core under the halo:

$$
\frac{Y_1 + 0.05}{Y_2 + 0.05}
$$

Code: `engine/src/annotation/check_colours.py`, functions `contrast` and `readable`.
Source: [S5]; the background is Starbench's choice: grey of 0.92 under the halo at an opacity of 0.7; the code gives no reason.

$Y_1$ and $Y_2$ are the relative luminance of the lighter and the darker colour, from linear sRGB values. A
colour below 4.5 gets a higher lightness at the same hue until it reaches 4.5. The script also prints the
smallest differences between the kinds for four kinds of colour vision [S6]. Kinds that stay close have
markers of different shapes.

The grid, the borders and the figure lines of each style stand in `LINES` with the opacity `scene.cpp`
paints them with. For them the script prints the contrast with the picture and the difference between the
figure lines and the other two. No least contrast is asked of them: they are guides and not text.

## Details of the drawing

These values stand in `scene.cpp` and are not on the pages of the methods. $e$ is the size of a label.

| Part | Value |
|---|---|
| Steps along borders and figure lines | about 12 pixels |
| Borders | $0.055e$ wide, at least 0.8 pixel, opacity 0.5 |
| Figure lines | $0.055e$ at opacity 0.5 in Quiet, $0.07e$ at 0.65 in Chart, $0.05e$ at 0.45 in Poster, at least 0.8 pixel |
| Break of a figure line | behind the camera, far outside the picture, or where two points lie a quarter of the width apart |
| Star at the end of a line | the brightest one of the list within 0.5′ |
| Name of a constellation | capitals of $0.95e$; places on a grid of $1.5e$, all four corners of the box in the constellation |
| Cost of such a place | distance to the middle in em, plus 6 times the brightness under it |
| Label of a very large object | tried at 0.6, 0.75 and 0.9 of the way to its outline, then at $3.5e$ to $12e$ from its centre |
| Side of the caption | the five most important objects count 5, 4, 3, 2 and 1; the bottom wins a tie |
| Caption in a corner | when it would cover more than a tenth of the most important object at the bottom and at the top; 0.4 of the width |

Two other ways were weighed for Poster's markers and not used. A cost for markers in the way only exchanges
places that all lie near the height of their objects, and gives up that leaders do not cross. A start
elsewhere on the edge of a marker gains at most half a marker and lets the leader point away from its object.
A leader is also not broken at a marker, since the gap at a large box would part it from its object. Names of
constellations are not drawn to the figure lines: the middle of the part in the picture is near the figure in
most fields.

## How to add a set or a correction

1. Add an `ObjectCatalogueSet` to `sets` in `catalogue_sets.cpp`, with every file's address, length and
   SHA-256. Fill in every field: the window, the command line and the credit line show them. The ReadMe comes
   first.
2. Write a reader and call it in `read_catalogue_set`.
3. Give the set its precision in `set_precision` and the beginning of its designations in
   `set_designation_prefix`. If other catalogues write the designation differently, extend
   `normalised_designation`.
4. Add a table with invented rows to the test of the layouts in `tests/annotation_sets_test.cpp`.
5. Name the set in the help of `objects` in `cli/main.cpp`, and record the source as
   [Contributing](../../CONTRIBUTING.md) says.

To correct an entry of OpenNGC, add a row to `corrections` in `object_catalogue.cpp`, with the reason as a
comment. A row can change the name, the size and the kind.

A new release of a file needs a new address, length and SHA-256. Files of the old release then count as
missing.

## Tests

| File | What it covers |
|---|---|
| `tests/annotation_test.cpp` | drawing, the checksum of the letters, the object list, reading, download and installation of the files, Quiet |
| `tests/annotation_sets_test.cpp` | older positions, the layout of each set, joining, boundaries, the legend |
| `tests/annotation_styles_test.cpp` | Poster and Chart |
| `tests/annotation_figures_test.cpp` | figure lines |
| `app/tests/object_catalogue_panel_test.cpp` | the question before a download, the lists kept in the window |
| `python/tests/test_annotation.py` | the Python functions |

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

Code: `engine/src/annotation/object_catalogue.cpp` (`download_object_catalogue`,
`install_object_catalogue_files`, `open_object_catalogue`, `field_object_list`),
`engine/src/annotation/catalogue_sets.cpp` (`read_catalogue_set`, `cross_identify`),
`engine/src/annotation/sky_frames.cpp` (`from_besselian`, `from_galactic`),
`engine/src/annotation/constellations.cpp` (`read_constellation_boundaries`, `read_constellation_lines`),
`engine/src/annotation/raster.cpp` (`fill`, `grown`), `engine/src/processes/annotate.cpp` (`Annotate`).

## Sources

- [S1] J. H. Lieske, T. Lederle, W. Fricke and B. Morando, "Expressions for the Precession Quantities Based
  upon the IAU (1976) System of Astronomical Constants", Astronomy and Astrophysics 58 (1977), 1-16. Used
  for: the angles of the precession.
- [S2] J. Meeus, "Astronomical Algorithms", 2nd ed. (1998), chapter 21. Used for: the form of the precession.
- [S3] ESA, "The Hipparcos and Tycho Catalogues", SP-1200 (1997), volume 1, section 1.5.3. Used for:
  galactic positions.
- [S4] P. F. Felzenszwalb and D. P. Huttenlocher, "Distance Transforms of Sampled Functions", Theory of
  Computing 8 (2012), 415-428. Used for: the halo.
- [S5] W3C, "Web Content Accessibility Guidelines (WCAG) 2.2", W3C Recommendation, 12 December
  2024, https://www.w3.org/TR/WCAG22/. Used for: the contrast.
- [S6] G. M. Machado, M. M. Oliveira and L. A. F. Fernandes, "A Physiologically-based Model for Simulation of
  Color Vision Deficiency", IEEE Transactions on Visualization and Computer Graphics 15 (2009), 1291-1298.
  Used for: colour vision.
- [S7] G. O. Abell, "The Distribution of Rich Clusters of Galaxies", Astrophysical Journal
  Supplement Series 3 (1958), 211. Used for: the size of a cluster of galaxies.

Sources of the figure lines. The data: O. Frohn, d3-celestial, release tag v0.7.32 of 2020-09-13
(BSD-3-Clause), `data/constellations.lines.json` (last changed 2020-03-20) and `data/readme.md`,
https://github.com/ofrohn/d3-celestial, whose readme names the IAU's charts as the source of the
lines, with some lines changed by its author; its issues 161 and 162, where the author answered
on 2026-12-04 that the IAU's data are credited under their own licence, CC BY 4.0, in the short
form the program uses, without naming the lines he changed; the
IAU's page of the constellations
(https://www.iau.org/public/themes/constellations/, read in the Internet Archive's copy of
2025-01-08, the page itself being gone) and its copyright page (copy of 2024-12-17).
Starbench takes d3-celestial's lines because their origin and licence are
stated by their source.
The [d3-celestial data inventory][sky-lines] lists the constellation lines separately.

[sky-lines]: https://github.com/ofrohn/d3-celestial/blob/master/readme.md
