<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Annotation layout

Used by: [Annotation](../processes/annotate.md)

Annotation marks the objects of a picture and writes their names beside them. This page describes
how it chooses the objects, draws their markers and finds a place for every label so that none
covers another, for the styles Quiet and Chart; the style Poster shares the choice of the objects
and is described in [Poster labelling](poster-labelling.md).

## Symbols

| Symbol | Meaning |
|---|---|
| $W$, $H$ | width and height of the picture, in pixels |
| $e$ | em: the size of the letters, in pixels; all other sizes are multiples of it |
| $T$ | Text size (`text_size`), 0.5 to 3 |
| $K$ | Marker size (`marker_size`), 0.5 to 3 |
| $V$ | visual magnitude of a star; a larger number is fainter |
| $V_\mathrm{lim}$ | faintest magnitude shown |
| $\phi$ | diagonal of the field, in degrees |
| $I$ | importance of an object |
| $n_\mathrm{M}$, $n_\mathrm{N}$, $n_\mathrm{C}$ | 1 if the object has a Messier number, a common name, a Caldwell number; else 0 |
| $g$ | size of the object: the longer side of its extent's box over the shorter side of the picture, at most 1 |
| $m$ | magnitude of the object, held between 0 and 20; 16 if unknown |
| $\rho_\mathrm{min}$, $\rho_\mathrm{max}$ | smallest and largest distance of the extent's outline from its centre, in pixels |
| $\rho_0$ | least radius of a marker, in pixels |
| $f$ | factor from the extent's outline to the marker's |
| $b$ | brightness step of a star, from 0 to 7 |
| $h$ | distance of a star from the start of its ticks, or from the end of a figure line, in pixels |
| $c$ | cost of a place for a label; the cheapest free place is taken |
| $k$ | rank of a place, from 0 |
| $B$ | mean brightness of the picture under a place: luminance, held between 0 and 1 |
| $l$ | distance of a label with a leader from its marker, in em |
| $\delta$, $\Delta\delta$, $\Delta\alpha$ | declination of the field's centre; steps of the grid in declination (arcseconds) and right ascension (seconds of time) |
| $p_1$, $p_2$, $p(t)$ | unit vectors to two stars and to a point between them, $t$ from 0 to 1 |
| $\omega$ | angle between $p_1$ and $p_2$ |
| $s$, $s'$ | sample of the picture before and after painting |
| $q$ | colour that is painted, from 0 to 1 per channel |
| $a$ | share of the pixel that a line or letter covers, times its opacity |

The *extent* of an object is the ellipse of its size and position angle in the catalogue, drawn on
the picture through the astrometric solution.

## Which style to take

| Style (`style`) | What it draws | When |
|---|---|---|
| Quiet (`quiet`), the default | thin markers in the shape and colour of each kind, labels beside them | the names are to stand in the picture, beside their objects |
| Chart (`chart`) | the symbols of a star atlas, white labels with a coloured dot, by default with legend and the borders, names and figure lines of the constellations | the picture is to look like a page of a star atlas |
| Poster (`poster`) | callouts in dark margins around the picture; see [Poster labelling](poster-labelling.md) | the picture is to stay nearly clean |

## Sizes

$$
e = \max\left(11, \frac{\min(W, H)}{60}\right) T
$$

Code: `engine/src/annotation/scene.cpp`, function `em_size`.
Starbench's choice: the size follows the picture's size, so that a picture shows the same at every
resolution; for the least size of 11 pixels the code gives no reason.

Lines are $0.075e$ wide, at least 1 pixel. Around every line lies a dark halo of $0.09e$, at least
0.75 pixel; around letters it is 1.6 times as wide. Halo (`halo`) is its opacity.

## Which objects are shown

An object is a candidate if its centre lies in the picture, its sort is switched on (`deep_sky`,
`stars`) and Hide (`hide`) does not name it.

**Stars** are shown down to the magnitude Faintest star (`star_limit`). At 0 the limit follows the
field:

$$
V_\mathrm{lim} = \min(7, \max(3.5, 5.5 - 1.5 \log_{10} \phi)) + \begin{cases}
-1 & \text{Few} \cr
0 & \text{Normal} \cr
1.5 & \text{Many}
\end{cases}
$$

Code: `engine/src/annotation/scene.cpp`, functions `automatic_star_limit` and `draw`.
Starbench's choice: the code gives no reason.

Stars with a common name are shown to 1.5 magnitudes fainter, also below a limit given by hand.
Stars known only by a Flamsteed number appear with Many alone. A star without a magnitude in the
catalogue is not shown.

**Deep-sky objects** are all shown if the shorter side of the field spans less than 2 degrees. In a
wider field an object needs a common name, a Messier or Caldwell number, or a major axis of at least
1 % of the shorter side (0.5 % with Many).

**Double entries** become one:

- Two entries that share a designation, or lie less than 10 arcseconds apart and are both stars or
  both no stars, are one object. The entry with more information stays.
- If an object that is no star has the name of a star within 300 arcseconds, only the star stays.
- If the names of two nebulae end alike and one centre lies within the other, only the larger stays.
- A star inside the nebula named after it, such as "Maia" and "Maia Nebula", keeps its marker, and
  the nebula's label names both.

## Importance

Labels are placed in the order of importance, so the important objects get the good places. For
objects that are no stars

$$
I = 1000 n_\mathrm{M} + 300 n_\mathrm{N} + 150 n_\mathrm{C} + 200 g + 40 \sqrt{g} + 8 (16 - m)
$$

Code: `engine/src/annotation/scene.cpp`, function `draw`.
Starbench's choice: fame first, then size, then brightness.

With Messier first (`messier_first`) switched off, $n_\mathrm{M}$ counts as 0. For stars

$$
I = 150 n_\mathrm{N} + 25 (7 - V)
$$

Code: `engine/src/annotation/scene.cpp`, function `draw`.
Starbench's choice: the code gives no reason.

Labels (`labels`) sets how many objects are taken from the top of this order: 8 with Few, 25 with
Normal, 60 with Many. If deep-sky objects are shown, stars take at most a third of them. Few takes
only Messier, Caldwell and named objects; if there are fewer than three, the most important others
fill up to three.

## Markers

A marker is drawn a little outside the extent. The outline of the extent is enlarged from its centre
by

$$
f = \max\left(1.22 - 0.16 \min\left(1, \max\left(0, \frac{\rho_\mathrm{max}/\rho_0 - 2}{8}\right)\right),
\frac{\rho_0}{\rho_\mathrm{max}}, \frac{\rho_0}{2\rho_\mathrm{min}}\right), \qquad
\rho_0 = 0.55 \thinspace e K
$$

Code: `engine/src/annotation/scene.cpp`, functions `marker_outline` and `build_marker`.
Starbench's choice: the line is to frame the object rather than cut through its faint outskirts.

The first term falls from 1.22 for a small object to 1.06 for a large one. The other two give the
marker its least size.

For an object without a size in the catalogue a circle of the radius $\rho_0$ takes the place of the
enlarged outline. The shape tells the kind:

| Kind | Quiet | Chart |
|---|---|---|
| Galaxy | ellipse, open at the ends of its axes; closed if its larger radius is below $1e$ | closed ellipse |
| Group of galaxies | dashed ellipse | ellipse of dashes and dots |
| Open cluster | dotted circle | dashed circle |
| Globular cluster | circle with four ticks inwards | circle with a cross, open at the core |
| Planetary nebula | circle with four ticks outwards | the same |
| Emission nebula, nebula of unknown kind | corner brackets | the same |
| Reflection nebula | corners of a diamond | corner brackets |
| Cluster with nebula | corner brackets around a dotted ellipse | corner brackets around a dashed ellipse |
| Dark nebula | dashed ellipse | the same |
| Supernova remnant | ring broken in four places | circle of round dots |
| Star, other | four ticks | the same |

The ticks of a star leave a gap that grows with its brightness. They are $0.4eK$ long and start at

$$
h = (0.35 + 0.07 b) e K, \qquad b = \min(7, \max(0, 6 - V))
$$

Code: `engine/src/annotation/scene.cpp`, function `build_marker`.
Starbench's choice: the code gives no reason.

An object whose extent is wider or higher than 0.9 of the picture gets no marker, because its
outline would run along the edges. It gets a [region label](#region-labels).

### Markers that meet

Two markers of one family become one if their boxes share more than a quarter of the smaller box and
the smaller has at least 0.15 of the area of the larger. The families are bright nebulae, open
clusters and dark nebulae. Two objects with different common names stay apart. The joint marker has
the shape of the more important object and surrounds both. Its label names that object and up to
three more, then how many are left: "NGC 1977, 1975, 1973".

Of any other two markers that meet, the larger gives way. Its lines are cut where they come within
$0.6e$ of the outline of the smaller, and pieces shorter than $0.3e$ are dropped.

## Placing the labels

### Free places

The picture is covered by a grid of square cells with sides of $e/6$, at least 2 pixels. Each cell
records what lies on it: a marker, a label, the caption, the compass, the scale bar, or the core of
a bright star. A cell counts as a core if its brightest pixel reaches 0.9 and the level that only
0.3 % of the cells exceed. If more than one in seven cells are cores, as in an overexposed picture,
cores are ignored.

A label may stand at a place only if

- its cells are free, and it lies inside the picture and $0.3e$ from the edge;
- it keeps $0.6e$ from the labels of other objects;
- it is nearer to its own marker than to any other, by at least $0.3e$, so that a name belongs to
  one object without doubt [S2]; a label with a leader keeps $0.45e$ from other markers instead;
- it stands beside a line of its marker that is really drawn, not beside a stretch that was cut away
  for another marker.

### Which place is taken

The labels are placed one after the other in the order of importance. Each takes the cheapest free
place, and a label once placed does not move again in that pass. The places are tried in three
groups.

Around the marker, at a distance of $0.3e$, there are eight places. Their order is above right,
above left, below left, below right, right, above, left, below. Inside a marker that is more than
three labels wide and four high there are two more, at the top and at the bottom:

$$
c = 6B + \begin{cases}
0.35 k & \text{around the marker} \cr
1 & \text{inside, top} \cr
1.5 & \text{inside, bottom}
\end{cases}
$$

Code: `engine/src/annotation/scene.cpp`, function `draw`.
Source: [S1] and [S2] for the eight places, their order and taking the best free one in turn; the
numbers are Starbench's choice: a label reads best over dark sky.

If none of these is free, the label moves away and a thin line, the leader, joins it to its marker.
Distances of $l = 1.5$, 2.5, 4 and 6 em are tried in 16 directions, the shortest first. The first
distance with a free place is taken, and among its directions the cheapest:

$$
c = 4 + l + 0.05 k + 6B
$$

Code: `engine/src/annotation/scene.cpp`, function `draw`.
Starbench's choice: the code gives no reason.

A leader crosses no label and no star core and, after its first $0.4e$, no other marker.

### Objects without a place

An object whose label finds no place is left out together with its marker, and a message names it.
If a joint marker finds no place, it is first parted into the markers of its objects. The placement
then runs again, since the cells of the objects left out are free now, at most four times in all. A
star named by its nebula's label gets a label of its own if that label stands more than $6e$ away.

## Text of a label

Label text (`name_rule`) chooses the designation, the common name or both.

| Part | Face | Size |
|---|---|---|
| designation of a Messier, Caldwell or named object | Inter Medium | $1e$ |
| designation of another object | Inter Regular | $0.88e$ |
| common name under the designation | Noto Serif Italic, grey | $0.85e$ |
| name of a star | Noto Serif Italic | $0.9e$ |
| designation under the name of a star | Inter Regular | $0.75e$ |

If two labels within $12e$ of each other share a common name, only the brighter object shows it.
Other designations (`other_designations`) adds up to three more designations of the object.

### Region labels

An object without a marker because of its size is named in spaced capitals of $1.2e$, with the
designation below, around its extent, inside it or, if neither is free, elsewhere up to $12e$ from
its centre; dark places are preferred, and the label keeps $3e$ from the middle of the object and
$1e$ from the markers of others.

## Colours

With Colour by kind (`colour_by_type`) every kind has a colour. In Quiet it contrasts with the light
of the kind itself. Switched off, all markers are light grey, and only the shape tells the kind.

| Kind | Quiet | Chart |
|---|---|---|
| Galaxy, group of galaxies | amber | amber |
| Open cluster | yellow | yellow |
| Globular cluster | yellow | orange |
| Planetary nebula | bluish green | bluish green |
| Emission nebula, cluster with nebula | light blue | light blue |
| Reflection nebula | pink | light blue |
| Nebula of unknown kind | light grey | light blue |
| Supernova remnant | lilac | pink |
| Dark nebula | greyish lilac | light grey |
| Star, other | near white, grey | near white, grey |

Code: `engine/src/annotation/scene.cpp`, functions `kind_colour` and `chart_colour`.
Source: [S4] as a guide for the palette of Chart; the palette of Quiet is Starbench's choice: light
blue stands out from the red of emission nebulae, pink from the blue of reflection nebulae.

In Quiet the designation has the colour of the marker. In Chart it is warm white, which reads on a
coloured nebula as on the dark sky, and a small disc before it shows the colour. Some pairs of
colours stay close; their markers differ in shape.

The legend (`legend`) shows the marker and name of each kind in the picture, the figure lines and
the borders. It appears only with two entries or more.

## Constellations

**Borders** (`constellation_borders`) are dashed. **Names** (`constellation_names`) are placed after
all labels, as near as possible to the middle of the constellation's part of the picture, with dark
places preferred as above. A name lies wholly inside its constellation; one without a free place is
not drawn. Each constellation is named once.

**Figure lines** (`constellation_lines`) join two stars along the great circle, the shortest way on
the sky. In a wide field this is a curve:

$$
p(t) = \frac{\sin((1 - t) \omega) \thinspace p_1 + \sin(t \omega) \thinspace p_2}{\sin \omega}
$$

Code: `engine/src/annotation/constellations.cpp`, function `great_circle_points`.
Source: [S3].

The points go through the astrometric solution with its distortion, and the line is clipped at the
edge of the picture [S5]. It stops short of its star, so that the star stays visible:

$$
h = \begin{cases}
\rho + 0.15 e & \text{a marker of the radius } \rho \text{ surrounds the star} \cr
(0.35 + 0.07 b) e K & \text{else}
\end{cases}
$$

Code: `engine/src/annotation/scene.cpp`, functions `figure_gap` and `finished_figure_lines`.
Starbench's choice: without a marker the line ends where the ticks of the star would start.

A marker surrounds the star if its centre is within $0.3e$ of it and its radius is at most $3e$. $b$
is that of the star in the catalogue; without one, $V = 4$. The lines take no part in the placing of
labels.

## Grid, scale bar and compass

The **grid** (`grid`) has lines of constant declination and right ascension, traced through the
solution. The step in declination is the largest round value, from 1″ to 30°, that is not above a
quarter of the shorter side of the field, or the value of Grid spacing (`grid_spacing`). The step in
right ascension is the largest round value with

$$
\Delta\alpha \le \frac{\Delta\delta}{15 \max(\cos \delta, 0.02)}
$$

Code: `engine/src/annotation/scene.cpp`, functions `draw` and `nice_step`.
Starbench's derivation: one second of time is 15 arcseconds on the equator and shrinks with
$\cos \delta$, so the meshes come out about as wide as high; 0.02 limits the step near a pole. The
least step is one second, also where the bound is smaller.

The values stand at the edges of the picture, declination first at the left and right, right
ascension first at the top and bottom, and only where there is room.

The **scale bar** (`scale_bar`) has the largest round length up to a sixth of the picture's width.
The **compass** (`compass`) takes the directions of north and east from the solution at its own
place. It is therefore right in a turned or mirrored picture.

## Caption

Place (`caption`) puts the caption into the picture or switches it off. It stands at the bottom or
the top, where it covers less of the five most important objects, or in a free corner if it would
cover too much of the most important one at both. With Band (`band`) a dark strip lies behind a
caption at the bottom or top; with Over the picture (`over_picture`), and in a corner, only the
letters are drawn. The picture keeps its size. With Off (`off`) the credit line still stands at the
bottom left, and the legend at the bottom right.

It holds a title (the most important object with a label), a line of data, the credit line (which
names every catalogue the picture used, broken between words over as many lines as it needs) and the
legend with only the kinds drawn; objects under it are left out.

## Painting

The parts are painted in this order: grid, borders, figure lines, caption band, halo, lines and
markers, letters. Each is laid over the picture by

$$
s' = s + a (q - s)
$$

Code: `engine/src/annotation/raster.cpp`, function `paint`.
Starbench's choice: the plain mixture of two colours by the share that is covered.

A mono picture gets the luminance of the colour, $0.2126 R + 0.7152 G + 0.0722 B$ of its red, green
and blue. The colours are meant for a stretched picture; on a linear one they are far brighter than
the sky, and Annotation says so.

## Edge cases

- Without an astrometric solution nothing is drawn, and a caution says so.
- A sample that is not finite counts as 0 where something is painted on it, and stays as it is
  elsewhere.
- An object whose centre lies outside the picture is not marked, even if a part of it is inside.
- If the solution cannot place the whole outline of an extent, the object is treated as one without
  a size.
- Poster in a picture too small for its margins is drawn as Quiet, with a caution.
- Near a pole the grid covers all right ascensions.

## Accuracy

The layout is checked with made-up fields, on the CPU. `tests/annotation_test.cpp` asserts that
labels lie inside the picture, keep $0.6e$ from each other and leave the core of a bright star free,
that leaders do not cross, that no other object's centre is nearer to a label without a leader than
its own by more than $0.3e$, and that the centres of the objects agree within $10^{-6}$ pixel after
a crop or a quarter turn. `tests/annotation_figures_test.cpp` asserts that the computed points of a
figure line lie in the picture and within 0.5 pixel of the arc, and the line midway between them
within 2 pixels. `tests/annotation_sets_test.cpp` and `tests/annotation_styles_test.cpp` assert that
an object left out has no marker, that the seven kinds tested have seven different symbols in Chart,
and that its legend lists exactly the kinds drawn.

## Sources

- [S1] J. Christensen, J. Marks and S. Shieber, "An Empirical Study of Algorithms for Point-Feature
  Label Placement", ACM Transactions on Graphics 14 (1995), 203-232. Used for: the eight places,
  their order, and placing labels one after the other.
- [S2] E. Imhof, "Positioning Names on Maps", The American Cartographer 2 (1975), 128-144. Used for:
  the order of the places, and the rule that a name belongs to one object without doubt.
- [S3] K. Shoemake, "Animating Rotation with Quaternion Curves", Computer Graphics 19(3)
  (Proceedings of SIGGRAPH 85), 1985, 245-254. Used for: points along a great circle.
- [S4] M. Okabe and K. Ito, "Color Universal Design (CUD): How to make figures and presentations
  that are friendly to colorblind people" (2002, modified 2008), https://jfly.uni-koeln.de/color/.
  Used for: a guide to the colours of Chart.
- [S5] Y.-D. Liang and B. A. Barsky, "A New Concept and Method for Line Clipping", ACM Transactions
  on Graphics 3 (1984), 1-22. Used for: clipping the figure lines at the edge of the picture.

The rule for joining markers and giving way is Starbench's own. The data behind objects, borders and
figures is described in [Annotation data](../developer/annotation-data.md).
