<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Poster labelling

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Styles

<!-- MOVED FROM docs/architecture.md 9086-9172 -->

- **Styles.** `style` chooses Quiet (all of the above, the default), Poster or Chart. A choice
  option can carry values it is meant with (`ChoiceOption::also_sets`): Chart's switch on
  `legend`, `constellation_borders`, `constellation_names` and `constellation_lines`.
  `ParameterSet::set` and `set_from_text` set them only where they were not given, before or
  after the style, and the window's form sets them when the user chooses the style; Quiet and
  Poster carry them off, and offer `constellation_lines` all the same. A stored step written
  before the figure lines existed lists no `constellation_lines`: its stored default
  (`BooleanParameter::stored_default`, false) stands for it and counts as given, so that Chart's
  `also_sets` does not switch the lines on and the step replays as it drew.
  Poster leaves `colour_by_type`, `legend` and `constellation_names` unused (`used_when`).
  **Chart** draws as Quiet does, with other markers and colours (`build_chart_marker`,
  `chart_colour`): an ellipse closed at every size (galaxies), a dash-dot ring (groups), a dashed
  circle (open clusters), a circle with a cross (globular), a circle with four outer spikes
  (planetary), corner brackets (emission, reflection and unknown nebulae, all "Bright nebula" in
  the legend), a dashed outline (dark nebulae), a dotted circle of round dots (supernova
  remnants), Quiet's ticks for stars; the legend draws these symbols. Its labels are warm white
  (#EEE8DC), each with a disc of 0.2 of its size in the kind's colour before it: rendered both
  ways over the red nebula of the review fields, designations in the kind's colour lost contrast
  where the nebula is bright and coloured, the warm white did not, and the symbol already tells
  the kind. **Poster** (`draw_poster`) runs after the selection and priority of Quiet. Its em is
  the longer side of the frame over 86 (at least 11 pixels) times Text size, so that the small
  capitals at 0.8 em are about 10 pixels high at 1080 pixels on the long side. Margins: 13 em at
  the left and right (only at one side, that of the more important objects, for a picture not
  wider than tall, 1.4 em at the other), 2.6 em at the top (1.4 without grid) and the caption's
  height at the bottom; a border of one plain colour that the picture already has (as Crop's
  mode Margins adds) is taken as margin where it is wider. The margins are painted over the
  picture, opaque (#121316), with a hairline at the frame; the picture keeps its size, so Poster
  serves as an adjustment layer, and the message names the pixels covered at each edge. A frame
  narrower than 12 em or lower than 8 em falls back to Quiet with a caution. Objects outside the
  frame are left out; an object larger than nine tenths of the frame gets no marker and gives the
  caption's title. Markers: rings (stars, objects under 1.6 em) or corner brackets around the
  extent, kept inside the frame, in warm white at 0.065 em with the halo; overlapping markers join
  as in Quiet, galaxies too, into one bracket box and one callout ("NGC 7240 and 7241", the kind
  in the plural), and a star in the nebula named after it is named by the nebula's callout; a
  larger marker gives way to a smaller one. Callouts: the common name (Noto Serif Italic, 1 em)
  or the designation (Inter Medium), then in small capitals of Inter Regular at 0.8 em, tracked
  by 0.08 em and wrapped at their dots, the designation, the kind and the size (a star's
  magnitude). At most 8, 16 or 24 by Labels (`poster_capacity`), by priority; those beyond are
  left out with their markers and named in the message, which says how many of the field's
  objects are shown. Placement after M. A. Bekos, M. Kaufmann, A. Symvonis and A. Wolff,
  "Boundary labeling: Models and efficient algorithms for rectangular maps", Computational
  Geometry 36 (2007) 215-236, with leaders of their type s: the objects
  are split at one x into the left and right margins, the split moved from the middle as far as
  the margins need room; per margin the callouts stand in the order of their places as near the
  heights of their objects as they fit, 0.55 em apart (an isotonic regression, pool adjacent
  violators); the objects are matched to the places by the least total length of the straight
  leaders to the frame (Hungarian method), which has no crossing, and places and matching are
  recomputed until they agree; a crossing left by unequal heights is removed by exchanging the
  two. A leader longer than 0.62 of the frame's width, or a crossing that stays, leaves the least
  important such object out, named in the message, and the callouts are placed again. Each leader
  runs straight from the edge of its marker to the frame and along the margin to its callout.
  No leader passes another object's marker: it keeps `poster_leader_clearance` (0.3 em, a little
  more than the two halos) from the box of the brackets on every side and from a ring's circle;
  markers that touch or lie within that of each other (a small galaxy in a large one, a star in
  its nebula) are exempt from each other, since the one's leader must start inside the other's
  room. The leaders in the margin need no rule: they run at their callout's height, and the
  callouts of a margin do not overlap. Where a leader passes a marker, the margin's stack is
  moved (`clear_markers`): the heights on the frame from which a straight line to the object would
  meet the markers in the way (their shadow, the part of each convex room between the object and
  the frame projected from the object onto the frame's edge) bound its port above or below them,
  with the object kept in its place in the order or moved to where its port now lies, and the
  stack is placed again as near the wished heights as those bounds let it (the same isotonic
  regression with bounds on each callout, `stacked_tops_within`; pool adjacent violators holds
  for any convex cost of each, here the squared distance within the bounds). Of the ways with no
  crossing and no overlong leader the one is kept whose most important object over a marker
  is the least important, then with the fewest such objects, then the shortest leaders, as long
  as it is clearer than before by that measure; at most four rounds per callout. An object still
  over a marker then tries the other margin, kept there where that leaves the leaders clearer by
  the same measure without a crossing (with the leaders of the other margin too) or an overlong
  leader. Only what stays after both is left out: the less important of the
  two objects, its marker too, named in the message ("found no way for a leader past another
  object's marker"), and the callouts are placed again; each such round leaves one out, so none
  stays silently. Leaving out was chosen over breaking the leader where it passes the marker,
  as cartographers break a line at a symbol: a break as long as a large bracket box parts the
  leader from its object, and leaving out is what Poster's limit already does. Weighed and not
  used: a cost for markers in the way in the least-cost matching (it only exchanges places that
  all stand near their objects' heights, which a leader beside a large marker cannot leave, and
  gives up the matching's freedom from crossings), and a start elsewhere on the marker's edge
  (it gains at most half a marker and lets the leader point away from the object). A field
  without a leader over a marker is laid out exactly as before. A joint designation too wide for
  the margin is shortened to its first ones and how many more ("IC 2002, 2000 +1").
  `tests/annotation_styles_test.cpp` checks on the eight random fields of 80 objects and on eight
  crowded ones (large nebulae and galaxies among small objects) that no leader crosses another,
  passes another object's marker or another callout, and that the callouts stand in their
  margins apart; the arrangement of the Virgo galaxies (a large marker between a small galaxy and
  its margin) as a case of its own; and an object closed off from both margins, which is left
  out with its marker and named in the message.

## Edge cases

## Accuracy

## Sources
