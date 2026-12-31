<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Poster labelling

Used by: [Annotation](../processes/annotate.md)

The style Poster of Annotation keeps the picture nearly free of text: small markers stay on the
objects, and their names stand as callouts in dark margins, joined to the markers by thin lines.
This page describes how the callouts are ordered and placed so that no line crosses another or runs
through the marker of another object; the choice of the objects is the one of
[Annotation layout](annotation-layout.md).

## Symbols

| Symbol | Meaning |
|---|---|
| $e$ | em: the size of the letters, in pixels; all other sizes are multiples of it |
| $L$ | longer side of the picture, without edges of one plain colour, in pixels |
| $T$ | Text size (`text_size`), 0.5 to 3 |
| $K$ | Marker size (`marker_size`), 0.5 to 3 |
| $r$ | radius of a ring, in pixels |
| $b$ | brightness step of a star, from 0 to 7 |
| $V$ | visual magnitude; 6 if unknown, which only happens for an object of the kind "other" |
| $n$ | number of callouts in a margin; $i$ and $k$ count them from the top, from 1 |
| $(x_i, y_i)$ | centre of the marker of callout $i$, in pixels |
| $h_i$ | height of callout $i$ |
| $o_i$ | distance from the top of callout $i$ to the height at which its leader arrives |
| $u_i$ | wished top of callout $i$: with it the leader would run level |
| $t_i$ | top of callout $i$ |
| $G$ | least gap between two callouts, $0.55e$ |
| $S_i$ | room that the callouts above callout $i$ need |
| $z_i$, $v_i$ | top and wished top without that room |
| $A$, $E$ | upper and lower edge of the frame |
| $x_\mathrm{F}$ | the left or right edge of the frame, where the leaders of a margin arrive |
| $\pi(i)$ | place given to object $i$ |
| $(p_x, p_y)$ | a corner of the room around another marker |
| $y_\mathrm{F}$ | height at which a line from the object through that corner meets the edge |

The *frame* is the part of the picture that the margins leave free. A *leader* is the line from a
marker to its callout. It runs straight to the edge of the frame and from there level to the text;
the bend is its *port*. $y$ grows downwards.

## Size and margins

$$
e = \max\left(11, \frac{L}{86}\right) T
$$

Code: `engine/src/annotation/scene.cpp`, function `poster_em_size`.
Starbench's choice: the small capitals of the callouts, $0.8e$, are then about 10 pixels high in a
picture of 1080 pixels on the longer side.

| Margin | Width |
|---|---|
| left, right | $13e$ |
| the side without callouts in a picture not wider than high | $1.4e$ |
| top | $2.6e$ with the coordinate grid, else $1.4e$ |
| bottom | the height of the caption, at least that of the top margin |

A picture that is not wider than high has callouts on one side only, so that it keeps most of its
width: on the side where, on average, its most important objects lie.

The margins are painted over the picture, opaque and almost black. The picture keeps its size, and a
message says how many pixels are covered at each edge. If the picture already has an edge of one
plain colour, as [Crop](../processes/crop.md) adds it, this edge serves as margin, and that much
less of the picture is covered; it may also be wider than the table says. Rows and columns count as
such an edge if all their pixels equal the pixel in the top left corner, up to two fifths of the
picture on each side.

### Moving the photograph

The opening leaves room for the caption, including rows that wrap after zooming. Let $m$ be the midpoint of the opening,
$c$ the chosen point of the source and $z$ the zoom in percent divided by 100. A source
point $p$ appears at $m + z(p-c)$. The original placement uses $c=m$ and $z=1$. Fit whole
picture excludes plain borders, sets $c$ to the centre of the remaining photograph and
uses the smaller of the opening-to-photograph width and height ratios. The field size in
the caption counts only the part of the photograph visible through the opening. The [geometric transform](geometric-transforms.md) moves the photograph
and its astrometric solution together. The same map moves the projected markers, boundaries
and constellation figures before clipping and placing the callouts.

## Which objects

Labels (`labels`) first takes 8, 25 or 60 objects by the rules of
[Annotation layout](annotation-layout.md). Of these, the most important 8 with Few, 16 with Normal
and 24 with Many can get a callout. The rest is left out with its markers and named in a message.

Objects outside the frame are left out. An object wider or higher than 0.9 of the frame gets no
marker. The most important object that is no star gives the caption its title, also if it is that
large.

## Markers

A star, or an object of the kind "other", gets a ring of the radius

$$
r = (0.42 + 0.05 b) e K, \qquad b = \min(7, \max(0, 6 - V))
$$

Code: `engine/src/annotation/scene.cpp`, function `build_poster_marker`.
Starbench's choice: the code gives no reason.

Any other object gets the box around its enlarged extent, as described in
[Annotation layout](annotation-layout.md), but with $\rho_0 = 0.5eK$. The box is cut off $0.15e$
inside the edge of the frame. A box whose longer side is below $1.6e$ becomes a ring. Of a larger
one only the corners are drawn. All markers are warm white, whatever the kind.

Markers join by the rule of Annotation layout, and here galaxies join too. Joined objects share one
box and one callout, such as "NGC 7240 and 7241", with the kind in the plural. A star in the nebula
named after it has no marker of its own; the callout of the nebula names it. Where two other markers
meet, the lines of the larger are cut within $0.5e$ of the smaller.

## Text of a callout

The first line is the common name in Noto Serif Italic or, without one, the designation in Inter
Medium, at $1e$. Below stand, in small capitals of $0.8e$, the designation, the kind, and the size
of the object or the magnitude of the star; joined objects show no size. Other designations
(`other_designations`) adds up to three more. Label text (`name_rule`) can leave out the name or the
designation. The small capitals are wrapped to the width of the margin. Joined designations that are
too wide for it are shortened, such as "IC 2002, 2000 +1".

## Left or right

The objects are split at one $x$: those left of it have their callouts in the left margin, the
others in the right one. The split starts at the middle of the frame and moves only as far as needed
for both margins to have room for their callouts. If no split gives enough room, the least important
object is left out.

## Places in a margin

The wished top of a callout is the one with which its leader runs level:

$$
u_i = y_i - o_i
$$

Code: `engine/src/annotation/scene.cpp`, function `draw_poster`.
Starbench's choice: the callout is to stand at the height of its object.

Objects at similar heights would put their callouts on top of each other. So the tops are sought
that lie nearest to the wished ones and still leave the gap:

$$
\min \sum_{i=1}^{n} (t_i - u_i)^2 \quad \text{with} \quad t_{i+1} \ge t_i + h_i + G, \quad
t_1 \ge A, \quad t_n + h_n \le E
$$

Code: `engine/src/annotation/scene.cpp`, function `stacked_tops`.
Starbench's choice: the code gives no reason.

Subtracting the room of the callouts above turns the condition into a plain order:

$$
S_i = \sum_{k < i} (h_k + G), \qquad z_i = t_i - S_i, \qquad v_i = u_i - S_i
$$

$$
\min \sum_{i=1}^{n} (z_i - v_i)^2 \quad \text{with} \quad z_1 \le z_2 \le \ldots \le z_n
$$

Code: `engine/src/annotation/scene.cpp`, function `stacked_tops`.
Starbench's derivation: from the problem above, by putting $t_i = z_i + S_i$; the gap condition
becomes $z_{i+1} \ge z_i$.

This is an isotonic regression, the best fit by values that never fall. It is solved by the
pool-adjacent-violators algorithm: go through the $v_i$ from the top; wherever a value is smaller
than the one before, both are replaced by their mean, and the mean is compared with the one before
it in the same way. Each $z_i$ is the mean of its pool. In the picture a pool is a group of callouts
that touch each other and lie, as a group, as near to their objects as they can. At last each $z_i$
is limited to the range from $A$ to $E - h_n - S_n$, so that the stack stays within the frame.

## Which object gets which place

The order from top to bottom must be chosen so that no leaders cross. The places found above are
given to the objects with the least total length of the leaders:

$$
\min_{\pi} \sum_{i=1}^{n} \sqrt{(x_\mathrm{F} - x_i)^2 + (t_{\pi(i)} + o_{\pi(i)} - y_i)^2}
$$

Code: `engine/src/annotation/scene.cpp`, functions `draw_poster` and `least_cost_assignment`.
Source: [S1] for leaders of this form and for the least total length, which has no crossing.

The assignment is computed by the Hungarian method.

If two leaders cross, exchanging their two places makes them shorter together, because a detour
through the crossing is longer than the straight way. The shortest total therefore has no crossing.

The callouts differ in height, so a new order gives new places. Places and order are computed in
turn until they agree, at most eight times; the result is not a proven best layout. A crossing that
is left then is removed by exchanging the two callouts.

## Leaders past other markers

A leader must not run through the marker of another object. It keeps $0.3e$ from every other marker:
from the box of its corners on every side, or from its ring. Two markers that touch, or lie within
$0.3e$ of each other, are exempt from each other, because a leader that starts at the one is already
in the room of the other.

A marker in the way throws a shadow on the edge of the frame, as if the object were a lamp. All
ports in the shadow have a leader through the marker. The shadow reaches from the smallest to the
largest of the heights

$$
y_\mathrm{F} = y_i + (p_y - y_i) \frac{x_\mathrm{F} - x_i}{p_x - x_i}
$$

Code: `engine/src/annotation/scene.cpp`, functions `shadow_on_edge` and `clearance_polygon`.
Starbench's derivation: the straight line from $(x_i, y_i)$ through $(p_x, p_y)$, taken at
$x = x_\mathrm{F}$.

$(p_x, p_y)$ runs over the corners of the marker's box, or of a polygon of 16 sides around its ring,
grown by $0.3e$ and cut to the part between the object and the edge. Where that part reaches
$p_x = x_i$, the shadow has no end on that side.

If a port lies in a shadow, it is moved just above or just below it, whichever is better, and the
callout keeps its rank in the order or moves to the rank that fits the new height. The other
callouts then make room: the places are computed again as above, with an upper or lower limit for
the callouts that were moved. A pool then takes its mean, limited to what all its members allow.

Code: `engine/src/annotation/scene.cpp`, functions `draw_poster` and `stacked_tops_within`.
Starbench's choice: a way counts as better if the most important object whose leader still runs
through a marker is less important than before, then if fewer such objects remain, then if the
leaders are shorter.

If this does not help, the object tries the other margin, where the picture has callouts on both
sides.

## What is left out

After all this some objects may still have no good leader. One of them is left out with its marker,
a message names it, and all callouts are placed again. This is repeated until none of these cases is
left:

- A leader is longer than 0.62 of the width of the frame. The least important such object goes.
- A crossing could not be removed. The least important of the objects whose leaders cross goes.
- A leader still runs through a marker. The less important of the two objects goes.

The margins do not grow. Few and Hide (`hide`) leave fewer objects that need a callout; Quiet and
Chart name more in the picture itself.

## Grid, caption and lines

**Coordinate grid** (`grid`): instead of lines, ticks of $0.45e$ stand on the frame, outwards at the
top and bottom, inwards at the sides. The steps are those of
[Annotation layout](annotation-layout.md), for the frame. Values stand above the frame, and inside
its left edge for the declination where no leader or marker is.

**Caption** (`caption`): it stands in the lower margin. The title is set in the serif italic at
$1.7e$, with the designation beside it. Below, in columns under small headers, stand the data that
are switched on: centre, field, orientation, date, optics, exposure and image credit. The credit
line follows. At the right stand the compass (`compass`), with north and east as they lie at the
centre of the frame, and the scale bar (`scale_bar`), whose length is the largest round value up to
a sixth of the frame's width and up to $7.5e$.

**Figure lines** (`constellation_lines`) are thinner ($0.05e$) and fainter (opacity 0.45) than in
the other styles. They stop short of the stars by the same rule, with the ring or box of a callout
as the marker. They do not influence the callouts. Constellation names and the legend are not drawn.

The parts are painted in this order: borders, figure lines, margins, a hairline around the frame,
ticks, halo, lines and markers, letters. The margins therefore cover what reaches beyond the frame.

## Edge cases

- If the frame would be narrower than $12e$ or lower than $8e$, the picture is drawn in the style
  Quiet, with a caution. A smaller Text size makes the margins narrower.
- If a plain edge would take two fifths of the picture or more on a side, none is taken as margin on
  any side.
- Without any object that is no star, the title is the position of the frame's centre, unless Title
  (`caption_title`) is given.
- If the leader starts at a ring, it begins $0.25e$ outside it; at corner brackets it begins at the
  edge of the box, and if it meets that edge between the corners, a short piece of the edge is drawn
  there.

## Accuracy

`tests/annotation_styles_test.cpp` checks the layout with made-up fields, on the CPU: eight random
fields of 80 objects and eight crowded ones with large nebulae and galaxies among small objects. No
leader crosses another, runs through the marker of another object or through a callout, and the
callouts stand apart within their margins. In the random fields at most three objects each are left
out because of a marker in the way, in the crowded ones together at most a quarter of the objects
shown. Separate cases check a large marker between a small galaxy and its margin, and an object that
markers close off from both margins: it is left out and named.

## Sources

- [S1] M. A. Bekos, M. Kaufmann, A. Symvonis and A. Wolff, "Boundary labeling: Models and efficient
  algorithms for rectangular maps", Computational Geometry 36 (2007), 215-236,
  doi:10.1016/j.comgeo.2006.05.003. Used for: callouts at the edges of a picture, straight leaders
  to the edge (type s), and the matching of least total length.
