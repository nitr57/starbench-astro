<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Annotation

`annotate` · Menu: Astrometry · Linear data: no · GPU: CPU only

Annotation marks and names the galaxies, nebulae, star clusters and bright stars of a picture. It
can add a coordinate grid, the figures of the constellations, a compass, a scale bar and a caption.

## When to use it

- Your picture is stretched and finished, and you want to show what is in it.
- You want to know which objects a plate-solved picture holds.
- The picture needs an astrometric solution. [Plate Solve](../procedures/plate_solve.md) finds it.
- Do not draw into a linear picture: the display stretch would brighten the lines and letters along
  with the sky.

## In the program

Process › Astrometry › Annotation draws into a plate-solved picture what it shows: a marker for each
galaxy, nebula, cluster and bright star, whose shape and colour tell the kind (an ellipse for a
galaxy along its size and angle, a dotted circle for an open cluster, corners for an emission
nebula, and so on, listed in a legend if you wish); a label with the designation and the common name
beside it, placed where it covers no star and as little bright sky as possible and nearer to its own
marker than to any other, with a short line where it has to stand further away; an object larger
than the picture is named across it in spaced capitals; the coordinate grid of right ascension and
declination with its values at the edges; a compass (east on the correct side also for a mirrored
picture); a scale bar; and a caption in a dark band across the bottom or the top of the picture,
whichever hides less of the main objects, with the field's centre, size and orientation and a credit
line for the catalogues.

### Which style

- **Quiet**: thin markers with the labels beside them, as described above.
- **Poster**: the names stand in dark margins around the picture.
- **Chart**: the symbols of a star atlas, with a legend.

[Annotation layout](../methods/annotation-layout.md) says when to take which.

### As an adjustment layer

The best place is an adjustment layer at the top of the finished picture (Layer › New Adjustment
Layer). The picture stays as it is, the layer can be changed or switched off, and an exported picture
carries the annotation. **Apply** draws into the target instead. The preview shows the annotation
while you change the settings.

### The catalogues in the window

A panel below the settings says whether the catalogue of objects is stored. While it is not, the
panel has the buttons **Download...** and **From Files...**.

The menu **Catalogues** lists the further catalogues. A stored one can be ticked. One that is not
stored has the size of its download behind its name:

1. Choose it. A question opens, with the buttons **Download** and **Not Now**.
2. Only after **Download** is it fetched. **Cancel** in the panel stops the download, and the menu is
   switched off until it ends.
3. When all its files are stored, the program ticks it.

The boundaries and the lines of the constellations stand at the end of the menu. They are fetched in
the same way, but are not ticked.

On a picture with an astrometric solution, Apply, New Adjustment Layer and a change of a layer's
settings are refused while something is missing that the settings ask for and do not hold already:
the catalogue of objects, a catalogue named in `catalogues`, or the boundaries for the borders and
names of the constellations. The message says what is missing. Missing constellation lines do not
stop the step.

### Caption

The caption never says where a picture was taken; the date, optics and exposure from the header
appear only when switched on, and a photographer's name only when typed in.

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

- Choosing a style also sets Legend, Constellation borders, Constellation names and Constellation
  lines: Chart switches them on, Quiet and Poster off. In the window you can change them afterwards.
  On the command line and in Python, a value you give yourself is kept.
- Poster does not use `colour_by_type`, `legend` and `constellation_names`.
- `objects`, `constellations` and `figures` are filled in by the program when it applies the step,
  makes a layer or changes the settings of a layer. Empty Objects to read the objects from the
  catalogues again.
- In `hide`, names are separated by commas or lines.

## Method

1. The astrometric solution is read from the header. Without one nothing is drawn.
2. The objects of the field come from `objects` or, if that is empty, from the stored catalogues.
   The boundaries and lines of the constellations come in the same way; for the lines see
   [S1] and [S2].
3. The most important objects are chosen, their markers are built, and each label gets a free
   place. An object whose label finds none is left out, its marker too.
4. Everything is painted over the picture, which keeps its size.

Code: `engine/src/processes/annotate.cpp`, function `compute`; `engine/src/annotation/scene.cpp`,
function `draw`.

In detail, with the names the code uses:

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

## Catalogues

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

Two method pages hold the mathematics:

- [Annotation layout](../methods/annotation-layout.md): the choice of the objects, the markers, the
  places of the labels, the grid and the caption, for Quiet and Chart.
- [Poster labelling](../methods/poster-labelling.md): the margins, the callouts and their lines, for
  Poster.

These parameters enter their formulas:

| Parameter | Symbol | What it changes |
|---|---|---|
| `text_size` | $T$ | the size of the letters, and with it every line, gap and margin |
| `marker_size` | $K$ | the least size of a marker, and the marks of stars |
| `labels` | the terms for Few, Normal and Many | how many objects are named, and the faintest star shown |
| `star_limit` | $V_\mathrm{lim}$, unless it is 0 | the faintest star shown |
| `messier_first` | $n_\mathrm{M}$ | the importance of Messier objects |
| `halo` | the opacity of the dark edge | how well lines and letters stand out |
| `grid_spacing` | $\Delta\delta$, unless it is 0 | the step of the grid in declination |

One rule belongs to the process alone. A picture is taken for linear, and a warning says so, if

$$
\operatorname{med} Y < 0.02, \qquad Y = 0.2126 R + 0.7152 G + 0.0722 B
$$

Code: `engine/src/processes/annotate.cpp`, function `median_luminance`.
Starbench's choice: the median of a linear picture is near black.

$R$, $G$ and $B$ are the first three channels of a pixel; in a picture of fewer than three channels,
$Y$ is the first channel. In a large picture the median goes over a regular sample of 20000 to 40000
pixels. Pixels without a finite value are left out.

## Edge cases, NaN and colour

- Without an astrometric solution the picture stays as it is, and a warning says so. A layer draws as
  soon as the picture below it has a solution.
- In a preview, on the command line and in Python, a missing catalogue does not stop the drawing: the
  picture is drawn without its objects. On the command line and in Python a warning says what is
  missing.
- The objects kept in the settings can come from other catalogues than `catalogues` names. On a
  picture with a solution, Apply, New Adjustment Layer and a change of a layer's settings then read
  the objects again. A preview, the command line and Python draw the kept ones; on the command line
  and in Python a warning says to empty Objects.
- If the lines of the constellations are not stored when the program applies the step or makes a
  layer, the settings keep that. No lines are drawn, and a warning says so. Once they are stored,
  empty Figures to have them drawn.
- A text in `objects`, `catalogues`, `constellations` or `figures` that cannot be read is refused
  before anything is drawn.
- The message after the step says how many objects of the field are labelled, and names those left
  out, at most twelve of them.
- Poster needs a picture of about 38 times the size of its letters across. A smaller one is drawn as
  Quiet, with a warning that names the size needed. The margins lie over the edges of the picture;
  the message says how many pixels they cover. To keep the whole picture, add a border first with
  [Crop](crop.md) in the mode Margins.
- NaN: a pixel without a value stays NaN where nothing is painted, and counts as black where a line
  or letter covers it.
- Values outside 0 to 1: stay as they are where nothing is painted.
- Colour: a mono picture gets the brightness of the colours and stays mono.
- Selection and mask: a selection limits the drawing to the selected part. A layer of Annotation can
  have a mask as any other layer.

## GPU

<!-- BEGIN GENERATED GPU annotate -->

The process runs on the CPU only.

<!-- END GENERATED GPU annotate -->

A chosen GPU device changes nothing for this process. The page
[GPU exactness](../methods/gpu-exactness.md) describes the processes that use one.

## From the command line and Python

- `starbench-cli apply annotate input.xisf output.xisf --style chart --labels few`; see
  [Command line](../cli.md). `starbench-cli objects status` says whether the catalogue is stored.
- `starbench.annotate(image, style="chart", labels="few")`; see [Python](../python.md). The image is
  changed in place. With `objects=starbench.field_objects(image)` the objects are read once and can
  be used again without the catalogue.

## Sources

- [S1] `constellations.lines.json` of d3-celestial by Olaf Frohn,
  <https://github.com/ofrohn/d3-celestial>; see
  [Sharing a result](../licensing.md#sharing-a-result). Used for: the constellation lines.
- [S2] The IAU and Sky & Telescope charts by Roger Sinnott and Rick Fienberg, with figures by Alan
  MacRobert, <https://www.iau.org/IAU/Astronomy-FAQs/Constellations.aspx>; see
  [Sharing a result](../licensing.md#sharing-a-result). Used for: the charts on which the
  constellation lines are based.

The sources of the methods are on the pages
[Annotation layout](../methods/annotation-layout.md#sources) and
[Poster labelling](../methods/poster-labelling.md#sources).

## See also

- [Annotation layout](../methods/annotation-layout.md) and
  [Poster labelling](../methods/poster-labelling.md)
- [Plate Solve](../procedures/plate_solve.md), which finds the solution
- [Annotation data](../developer/annotation-data.md), the catalogues and how they are read
- [Crop](crop.md), to add room for the margins of Poster
