<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Annotation

This page is not written yet.

`annotate` · Menu: Astrometry · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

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

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU annotate -->

The process runs on the CPU only.

<!-- END GENERATED GPU annotate -->

## From the command line and Python

## Sources

## See also
