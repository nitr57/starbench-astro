<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Annotation

This page holds text moved from the former documentation and is not rewritten yet.

`annotate` · Menu: Astrometry · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1553-1607 -->

Process › Astrometry › Annotation draws into a plate-solved picture what it shows: a marker for
each galaxy, nebula, cluster and bright star, whose shape and colour tell the kind (an ellipse
for a galaxy along its size and angle, a dotted circle for an open cluster, corners for an
emission nebula, and so on, listed in a legend if you wish); a label with the designation and
the common name
beside it, placed where it covers no star and as little bright sky as possible and nearer to its
own marker than to any other, with a short line where it has to stand further away; an object
larger than the picture is named across it in spaced capitals; the coordinate grid of right
ascension and declination with its values at the edges; a compass (east on the correct side also
for a mirrored picture); a scale bar; and a caption in a dark band across the bottom or the top of
the picture, whichever hides less of the main objects, with the field's centre, size and
orientation and a credit line for the catalogues. Its place is an adjustment
layer at the top of the finished, stretched picture (Layer › New Adjustment Layer): the picture
stays as it is, the layer can be switched off or changed, and an export carries the annotation.
Drawn into a linear picture, the display stretch would brighten its lines with the sky; it says
so.

Style chooses the look. Quiet, the default, is the one described here. Poster keeps the picture
nearly clean: small corner brackets (rings for stars and small objects) mark the objects, and
their names stand as callouts in dark margins at the left and right, the common name in a serif
italic and the designation, kind and size in small capitals below it, each joined to its marker
by a line that bends once at the picture's edge; no two lines cross, overlapping objects share one
callout ("NGC 7240 and 7241"), the coordinates are ticks on the frame, and the caption below the
picture sets its data in columns beside the compass and the scale bar. Poster holds at most 8
callouts at Few, 16 at Normal and 24 at Many, the most important first; the message names those
left out, whose markers go too, and says how many of the field's objects are shown. Its margins
lie over the edges of the picture, which keeps its size (so it works as an adjustment layer); the
message says how many pixels they cover, and room added first with Crop (mode Margins), a border
of one plain colour, becomes the margins instead. A picture taller than wide keeps its callouts in
one margin. Chart draws the picture full-bleed with the symbols of a star atlas, one shape and
one colour per kind (an ellipse for a galaxy, a dashed circle for an open cluster, a circle with a
cross for a globular cluster, a circle with spikes for a planetary nebula, corner brackets for a
bright nebula, a dashed outline for a dark nebula, a dotted circle for a supernova remnant), warm
white labels with a small disc of the kind's colour, the grid labelled on the picture, the
constellations' borders, names and figure lines, and a legend of the symbols drawn, all on
unless set otherwise; the caption stands in a strip.

Labels chooses how many objects get one: Few at most eight of the notable ones (Messier,
Caldwell and named objects, named stars), Normal two dozen, Many five dozen with fainter stars and
smaller objects; Messier objects first, then objects with a common name, then the largest and
brightest; an object whose label finds no free place is left out, its marker too, and the
message names it. Nebulae or clusters of about one size whose markers overlap share one marker and
one label ("NGC 1977, 1975, 1973"); where a small marker lies within a larger one, the larger
one's lines stop short of it, so that no two markers run into one closed box. Text size
scales every letter and line, which otherwise follow the picture's size. The folded sections hold
the rest: which objects, the label text, the faintest star, a list of objects to hide, the
markers' size, colours, halo and legend (off unless chosen, and drawn only where the picture
shows more than one kind), the grid and its spacing, the borders and names of the constellations
(off unless chosen; a name gives way to every label and is printed once, in spaced capitals, where
it covers nothing), the constellation lines (the stick figures that join a constellation's
stars, on in Chart and offered in Quiet and Poster; thin solid lines in a calm blue under every
marker and label, stopping short of the stars they join), the compass, the scale bar, and the
caption's place and lines. The caption never says where a picture was taken; the date, optics
and exposure from the header appear only when switched on, and a photographer's name only when
typed in.

## Parameters

<!-- BEGIN GENERATED PARAMETERS annotate -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Style | `style` | | one of `quiet`, `poster`, `chart` | `quiet` | | The look of the annotation: in the picture, quietly; as callouts in margins around it; or as a chart with atlas symbols.<br>`quiet` (Quiet): Thin markers coloured by kind, the labels beside them, the caption in a band. Sets `legend` to `false`, `constellation_borders` to `false`, `constellation_names` to `false`, `constellation_lines` to `false` unless given.<br>`poster` (Poster): Corner brackets in the picture, the names as callouts in dark margins around it, joined by lines that never cross; at most 16 callouts at Normal. Sets `legend` to `false`, `constellation_borders` to `false`, `constellation_names` to `false`, `constellation_lines` to `false` unless given.<br>`chart` (Chart): Atlas symbols and a colour for each kind, the grid, the constellations and the legend; switches on Legend, Constellation borders, Constellation names and Constellation lines unless they are given. Sets `legend` to `true`, `constellation_borders` to `true`, `constellation_names` to `true`, `constellation_lines` to `true` unless given. |
| Labels | `labels` | | one of `few`, `normal`, `many` | `normal` | | How many objects get a label: the most important first.<br>`few` (Few): At most eight: Messier, Caldwell and named objects, named stars.<br>`normal` (Normal): About two dozen labels.<br>`many` (Many): About five dozen, with fainter stars and smaller objects. |
| Text size | `text_size` | | real number from 0.5 to 3 | `1` | | Scales every text and line. At 1 the letters are set at a sixtieth of the picture's shorter side, at least 11 pixels. |
| Deep-sky objects | `deep_sky` | Labels | `true` or `false` | `true` | | Marks and names galaxies, nebulae and star clusters. |
| Stars | `stars` | Labels | `true` or `false` | `true` | | Marks and names bright stars: their proper names and Bayer or Flamsteed designations. |
| Label text | `name_rule` | Labels | one of `name_and_designation`, `designation`, `name` | `name_and_designation` | | What a label says.<br>`name_and_designation` (Designation and name): The designation, and the common name below it.<br>`designation` (Designation): Only the designation.<br>`name` (Name): The common name, else the designation. |
| Messier first | `messier_first` | Labels | `true` or `false` | `true` | | Labels an object with a Messier number by it (M 42 rather than NGC 1976) and gives Messier objects a label before all others. |
| Faintest star | `star_limit` | Labels | real number from 0 to 9 mag | `0` mag | `stars` is `true` | The faintest V magnitude of a star that gets a label; named stars to 1.5 magnitudes fainter. 0 chooses it by the field's size and Labels. |
| Hide | `hide` | Labels | text of at most 4000 bytes | empty | | Objects to leave out, by designation or name, separated by commas or lines, such as M 43, NGC 1977.<br>Examples: `M 43, NGC 1977` |
| Catalogues | `catalogues` | Labels | text of at most 400 bytes | empty | | Further catalogues whose objects are drawn, by name, separated by commas: sharpless (Sharpless: H II regions), vdb (van den Bergh: reflection nebulae), barnard (Barnard: dark nebulae), lbn (Lynds: bright nebulae (LBN)), ldn (Lynds: dark nebulae (LDN)), sepn (Strasbourg-ESO: planetary nebulae), arp (Arp: peculiar galaxies), hickson (Hickson: compact groups of galaxies), ugc (Uppsala General Catalogue of galaxies (UGC)), abell (Abell: rich clusters of galaxies). Each is fetched once with your consent; empty for the object catalogue alone.<br>Examples: `sharpless, barnard, ldn` |
| Other designations | `other_designations` | Labels | `true` or `false` | `false` | | Adds an object's designations in other catalogues to its label, three at most. |
| Objects | `objects` | Labels | text of at most 32000 bytes | empty | | The objects of the picture's field, one per line, as the object catalogue gives them; filled in when the layer is made, so that it draws the same without the catalogue. Empty: they are read from the installed catalogue.<br>Examples: `galaxy \| NGC 7331 \| C 30 \| \| 339.2667 \| 34.4156 \| 10.5 \| 3.7 \| 171 \| 9.5 \| Peg` |
| Marker size | `marker_size` | Markers | real number from 0.5 to 3 | `1` | | Scales the markers of objects smaller than the smallest marker, and those of stars. |
| Colour by kind | `colour_by_type` | Markers | `true` or `false` | `true` | `style` is `quiet` or `chart` | Gives each kind of object its own colour; off, every marker is light grey and only its shape tells the kind. |
| Halo | `halo` | Markers | real number from 0 to 1 | `0.7` | | The strength of the dark edge around lines and letters that keeps them readable over bright nebulae. |
| Legend | `legend` | Markers | `true` or `false` | `false` | `style` is `quiet` or `chart` | Shows the kinds of the markers drawn, in the caption: only what the picture shows, and only where it has more than one kind (the borders of constellations count as one). |
| Coordinate grid | `grid` | Grid | `true` or `false` | `true` | | Draws lines of right ascension and declination, with their values at the edges; Poster marks them with ticks on the frame instead. |
| Grid spacing | `grid_spacing` | Grid | real number from 0 to 1800 arcmin | `0` arcmin | `grid` is `true` | The spacing of the lines of declination; the lines of right ascension follow. 0 chooses the largest round spacing with at least four lines across the shorter side. |
| Constellation borders | `constellation_borders` | Grid | `true` or `false` | `false` | | Draws the borders of the constellations as the IAU drew them, dashed. Needs the catalogue of the boundaries, fetched once with your consent. |
| Constellation names | `constellation_names` | Grid | `true` or `false` | `false` | `style` is `quiet` or `chart` | Names each constellation of the picture once, in spaced capitals, where it covers no label, marker or star; names give way to every label. |
| Constellation lines | `constellation_lines` | Grid | `true` or `false` | `false` | | Draws the figures of the constellations: thin solid lines from star to star, under the markers and labels, each stopping short of the stars it joins. Needs the figure lines of the constellations, fetched once with your consent (Catalogues, below the settings); without them the picture is drawn without the lines and the message says so. |
| Boundaries | `constellations` | Grid | text of at most 32000 bytes | empty | `constellation_borders` is `true` | The boundaries of the constellations about the picture's field, one constellation per line: its abbreviation and the corners of its outline at the equinox of B1875 (right ascension in hours, declination in degrees); filled in when the layer is made, so that it draws the same without the catalogue. Empty: they are read from the stored boundaries.<br>Examples: `ORI 4.68333 15.5, 6.21667 15.5, 6.21667 -11, 4.68333 -11` |
| Figures | `figures` | Grid | text of at most 32000 bytes | empty | `constellation_lines` is `true` | The figure lines of the constellations about the picture's field, a row per line: the constellation's abbreviation and the stars the line joins, each right ascension in hours and declination in degrees (J2000), separated by commas; filled in when the layer is made, so that it draws the same without the stored lines. Empty: they are read from the stored figure lines.<br>Examples: `Ori 5.919529 7.407064, 5.418851 6.349703` |
| Compass | `compass` | Grid | `true` or `false` | `true` | | Shows north and east. |
| Scale bar | `scale_bar` | Grid | `true` or `false` | `true` | | Shows a bar of a round angular length. |
| Place | `caption` | Caption | one of `band`, `over_picture`, `off` | `band` | | Where the caption with the field's data and the legend goes. Poster sets its caption in the margin below the picture, with Band and Over the picture alike.<br>`band` (Band): A dark band across the bottom or the top of the picture, inside it, where it hides less.<br>`over_picture` (Over the picture): At the bottom or the top of the picture, without a band.<br>`off` (Off): No caption. |
| Title | `caption_title` | Caption | text of at most 200 bytes | empty | `caption` is `band` or `over_picture` | The caption's first line; empty for the most prominent object with a label.<br>Examples: `The Bubble Nebula` |
| Centre | `caption_centre` | Caption | `true` or `false` | `true` | `caption` is `band` or `over_picture` | The right ascension and declination of the centre. |
| Field | `caption_field` | Caption | `true` or `false` | `true` | `caption` is `band` or `over_picture` | The field's size and the pixel scale. |
| Orientation | `caption_orientation` | Caption | `true` or `false` | `true` | `caption` is `band` or `over_picture` | Where north lies, and whether the picture is mirrored. |
| Date | `caption_date` | Caption | `true` or `false` | `false` | `caption` is `band` or `over_picture` | The date of the observation (DATE-OBS). |
| Optics | `caption_optics` | Caption | `true` or `false` | `false` | `caption` is `band` or `over_picture` | Telescope, focal length and camera, from the header. |
| Exposure | `caption_exposure` | Caption | `true` or `false` | `false` | `caption` is `band` or `over_picture` | The total exposure and the frames, from the header. |
| Photographer | `photographer` | Caption | text of at most 200 bytes | empty | `caption` is `band` or `over_picture` | A name shown in the caption with a copyright sign; empty for none.<br>Examples: `A. Observer` |
| Credit line | `credit_line` | Caption | `true` or `false` | `true` | `caption` is `band` or `over_picture` | Names the catalogues of the objects under the caption, as their licences ask. |

<!-- END GENERATED PARAMETERS annotate -->

## Method

<!-- MOVED FROM docs/architecture.md 8875-8879 -->

The process `annotate` (`engine/src/processes/annotate.cpp`) draws into a picture with an
astrometric solution the markers and labels of its objects, a coordinate grid, a compass, a
scale bar and a caption. It keeps the size and declares that the result is no longer linear. Its
parts, in `engine/src/annotation/` and without Qt, so that the command line and Python draw the
same:

<!-- MOVED FROM docs/architecture.md 9196-9217 -->

`compute` reads the solution from the header; without one it draws nothing and says why. Without
objects in the parameter it opens the catalogue with the sets that `catalogues` names, and says
how to get one that is missing; the same for the boundaries when borders or names are drawn. A
picture whose median brightness is below 0.02 is taken as linear, with a caution. Figure lines
drawn come from `figures`, or, where it is empty, from the stored set; without the set the
picture is drawn without them and a caution says what to fetch and where (the menu Catalogues,
`starbench-cli objects download --set constellation_lines`,
`starbench.download_object_catalogue(sets=["constellation_lines"])`); the step never fails for
them. The program
(`app/src/object_catalogue_panel.*`) settles the objects of the field into the parameter when
`annotate` is applied or becomes an adjustment layer (`with_field_objects`), and the boundaries
of the constellations into `constellations`, and the figure lines into `figures`, so that a
project draws the same without the catalogue. Without the figure lines stored, `figures` keeps
`figure_list_not_stored` instead of refusing the step: the layer draws no lines, says so, and
says to empty Figures once they are fetched; the panel's status line says that they are missing
while the settings ask for them. Its window has a panel that shows the catalogue's state, asks
before a download
(naming each file, server, size and licence) and runs it on a thread of the pool, and a menu
Catalogues that ticks the further catalogues into `catalogues` one by one, fetching one first,
after the same question, where it is not stored. `starbench-cli objects` and
`starbench.download_object_catalogue()` do the same; all three share the folder `objects` beside the
star catalogue's cache (`STARBENCH_OBJECT_CATALOGUE` names another).

## Catalogues

<!-- MOVED FROM README.md 1609-1640 -->

The objects come from catalogues that Starbench does not ship: OpenNGC by Mattia Verga (NGC, IC,
Messier, Caldwell and more, with common names; CC BY-SA 4.0), the IAU Catalog of Star Names and
the Bright Star Catalogue (5th Revised Ed.), about 4.5 MB together. The window of Annotation says
whether they are stored; Download... names each file, its server, size and licence before
anything is sent, and fetches them once, each checked against the SHA-256 of the version
Starbench expects. From Files... takes files fetched by other means, recognised by their
checksums. The program, the command line and Python share one copy, next to the cache of the star
catalogue. A layer of Annotation keeps the objects of its picture's field in its settings, so it
draws the same again without the catalogue, after a crop or a rotation, and on another computer.
Before publishing a picture or project, check the
[catalogue credits](../licensing.md#sharing-a-result).

Further catalogues are optional, each ticked in the menu Catalogues of the window and fetched once,
after the same question for its own files: Sharpless's H II regions (Sh 2), Lynds's bright and dark
nebulae (LBN, LDN), Barnard's dark nebulae, van den Bergh's reflection nebulae (vdB), Arp's
peculiar galaxies, Hickson's compact groups (HCG), the Uppsala General Catalogue of galaxies (UGC),
Abell's clusters of galaxies and the Strasbourg-ESO catalogue of planetary nebulae, as tables of
VizieR (CDS, Strasbourg) with their ReadMe; none of the ReadMes states a licence, and the window
says so. Their positions, given at B1875, B1950 or in galactic coordinates, are brought to J2000
by Starbench's own precession. An object listed in several catalogues is drawn once, under its
best-known designation (Messier, then NGC and IC, then the others), found by a designation the
catalogues share or by position, kind and size; Other designations adds the rest to its label. The
borders of the constellations need their boundaries (VizieR VI/49, the IAU's of 1930), fetched the
same way, and are drawn along the sky as the IAU drew them, as arcs of the parallels of 1875. The
constellation lines need the figure lines of the constellations, the last entry of the menu
(36 kB): the lines of the IAU's constellation charts, made with Sky & Telescope and published
under Creative Commons Attribution 4.0, from the file of d3-celestial by Olaf Frohn (BSD 3-Clause)
at raw.githubusercontent.com, fetched after the same question. Without them a picture is drawn
without its lines, and the message and the window say what to fetch. A layer keeps the lines of
its field, as it keeps its objects. The credit line names each catalogue a picture uses.
For a caption or accompanying notes, see the
[constellation line credit](../licensing.md#sharing-a-result).

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU annotate -->

The process runs on the CPU only.

<!-- END GENERATED GPU annotate -->

## From the command line and Python

## Sources

## See also
