<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Annotation layout

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Annotation

<!-- MOVED FROM docs/architecture.md 8984-9085 -->

- **Scene** (`scene.*`). The size of the letters, em, is the picture's shorter side over 60, at
  least 11 pixels, times Text size; lines are 0.075 em wide. Selection: objects hidden by Hide
  are left out; in a field whose shorter side spans 2 degrees or more only named, Messier and
  Caldwell objects and those at least 1 % of the shorter side stay (0.5 % at Many); stars down
  to the faintest star of the setting (by default from the field's size, 1 magnitude brighter at
  Few and 1.5 fainter at Many), named ones 1.5 magnitudes fainter, stars with only a Flamsteed
  number at Many. Few takes only Messier, Caldwell and named objects and named stars, at most
  eight (the most important others make up three where a field has fewer). Entries that share a
  designation, or lie within 10 arcseconds as the same sort, are one object; a nebula named after
  a star gives way to the star; of two nebulae whose names end alike, one inside the other, the
  larger stays; a star inside the nebula named after it ("Maia", "Maia Nebula") keeps its
  marker and the nebula's label names both. Priority: Messier, then named, then Caldwell, then
  size and brightness; at most a third of the labels go to stars. The layer under
  everything else is a grid of cells of a sixth of an em that records markers, labels, reserved
  places (caption, compass, scale bar) and the cores of bright stars (cells at the 99.7th
  percentile of brightness and at least 0.9), and the brightness of the picture. Labels are
  placed greedily in priority order: eight candidates around the marker 0.3 em away, ranked as
  cartographers rank them (S. Christensen, J. Marks and S. Shieber, "An Empirical Study of
  Algorithms for Point-Feature Label Placement", ACM Transactions on Graphics 14 (1995) 203-232,
  after E. Imhof, "Positioning Names on Maps", The American Cartographer 2 (1975) 128-144), then
  places inside a large marker, then leaders at 1.5 to 6 em in 16 directions; a candidate must be
  free and inside the picture, at least 0.6 em from the labels of other objects, and nearer to
  its own marker than to any other by 0.3 em (Imhof's rule that a name belongs unambiguously to
  its feature; with a leader, 0.45 em clear of other markers), and the cost adds the rank, the
  brightness under it and the leader's length; a leader crosses no other marker. A label stands
  at most 1 em farther from the lines of its marker as drawn than from its outline (a leader
  starts within 0.5 em of one), so not where those lines gave way to another marker. An object
  whose label finds no place is left out with its marker and named in a message: the placement
  runs again, at most four times, without the markers of the objects left out, so that their
  cells are free for the others and no marker stands without its label; a joint marker whose
  label finds no place is first parted into the markers of its objects, each with its own label,
  and a star that shares the label of the nebula named after it gets its own where that label
  stands more than 6 em from it. Labels: Messier, Caldwell and named objects in Inter Medium at
  1 em, other
  objects in Regular at 0.88 em, the designation in the colour of the kind, the common name in
  Noto Serif Italic at 0.85 em below it in grey; star names in the serif at 0.9 em, their Bayer or
  Flamsteed designation at 0.75 em; a common name two labels within 12 em share is printed once,
  under the brighter. An object larger than nine tenths of the picture's width or height gets no
  marker but a region label: its name in capitals spaced by 0.15 em at 1.2 em, the designation
  below, placed around its extent or inside it at least 0.6 of the way out where the picture is
  darkest, never within 3 em of its middle. Markers per kind: an ellipse at the object's size and
  angle, broken at the ends of its axes (galaxies; closed below 1 em across), dashed for groups
  and dark nebulae, a dotted circle (open clusters), a circle with inner ticks (globular), with
  outer ticks (planetary), corner brackets (emission, and grey for a nebula of unknown kind), the
  corners of a diamond (reflection), a broken ring (supernova remnants), four ticks (stars), and
  for a cluster with nebula the brackets with a dashed ring inscribed in them. Markers of nebulae,
  of open clusters, and of dark nebulae, each family on its own, join where their boxes overlap by
  more than a quarter of the smaller and the smaller is at least 0.15 of the larger in area, unless
  both have common names of their own: one marker of the leading (most important) object's kind
  around both boxes, and one label, "NGC 1977, 1975, 1973" (after three, "+2"). Of any other two
  markers that meet, the larger gives way to the smaller: its lines are cut where they enter the
  smaller marker's outline grown by 0.6 em, and pieces shorter than 0.3 em are dropped, so that two
  markers never run into one closed box. With Other designations the label adds up to three further
  designations of the object. The legend, off by default, draws each kind's marker at a fixed size
  in a box of 1.4 by 0.9 em, and a piece of the dashed border; it is drawn only for what the picture
  shows and only with two entries or more. Borders of constellations, chosen, are dashed lines (0.5
  em, gaps 0.3 em) in a pale ochre at half opacity under the halo. Names of constellations, chosen,
  are placed after every label, in spaced capitals (0.35 em) at 0.95 em, on a grid of places 1.5 em
  apart whose box lies wholly in the constellation and covers no label, marker, reserved place or
  star core, nearest the middle of the constellation's part of the picture and on dark sky; each
  name once, none where no place is free. Figure lines, chosen (Chart's default), are drawn as an
  atlas draws them and take no part in the placing of labels: each arc between two stars that
  passes within 1.5 times the field's radius is followed along its great circle (spherical
  linear interpolation, K. Shoemake, SIGGRAPH 1985) in steps of about twelve pixels, each point
  through the solution with its distortion; a piece ends where a point falls behind the camera
  or more than half the picture outside it, or where two points lie a quarter of the picture
  apart (the projection's horizon between them), so that no segment passes through the point at
  infinity; pieces that do not reach the picture are left out, and the rest is clipped at the
  frame (Liang and Barsky). A line stops short of a star it ends on: where a marker is drawn
  within 0.3 em of the star (one at most 3 em across), 0.15 em beyond its edge; else where the
  ticks of a star's marker of the star's magnitude would begin, (0.35 + 0.07 b) em times Marker
  size, with b = 6 - V held between 0 and 7 and V the magnitude of the brightest star among the
  field's objects within half an arcminute (4 where there is none). So the star stays visible
  and the line still points at it. The lines are solid, 0.055 em wide in Quiet and 0.07 em in Chart
  (at least 0.8 pixels), in a light blue (#8FB0E8) at 0.5 and 0.65: a cool hue apart from the
  warm dashed borders, and stronger and more saturated than the grey grid at 0.2;
  `check_colours.py` prints their contrast and their differences from the grid and the borders
  under the simulated colour-vision deficiencies. Over a blue nebula the lines and the grid come
  close in colour, and their form tells them apart. The legend has an entry for them, a piece of
  line between two dots, wherever it has one for the border, before it. Names keep their own
  rule: a name is placed in its constellation's part of the picture, which the figure's stars lie
  in already; a preference for places near the figure was weighed and not built, since the
  middle of the constellation's part is near its figure in most fields and a further term would
  move names onto the lines' stars and labels.
  The colours contrast with the light of each kind (light blue on emission nebulae,
  pink on reflection nebulae, yellow for clusters, amber for galaxies); `check_colours.py`
  raises the CIE lightness where the contrast with the halo over a bright core would fall below
  4.5 and checks their differences under the colour-vision deficiencies of G. M. Machado, M. M.
  Oliveira and L. A. F. Fernandes, IEEE TVCG 15 (2009) 1291-1298. The grid's step is the largest
  round value that gives at least four lines across the shorter side; its lines are traced
  through the solution and their values written at the edges where free, above a line at the
  left and right edges and to its right at the top and bottom. The compass draws north and east
  from the solution at its place, so a mirrored or rotated picture shows them where they are.
  The caption band (0.92 opaque, with a hairline at its edge) takes the bottom or the top of the
  picture, whichever covers less of the five most important objects (weighted 5 to 1; the
  bottom on a tie); where both would cut more than a tenth of the most important one it becomes
  a compact block over the picture in the darkest free corner, at most 0.4 of the width. The
  picture keeps its size; no margin is added. It holds a title (the most important object with a
  label), a line of data, the credit line (which names every catalogue the picture used, broken
  between words over as many lines as it needs) and the legend with only the kinds drawn;
  objects under it are left out. Painting order: grid, borders, figure lines, band, halo, lines,
  letters; so the markers, labels and grid labels lie above the figure lines.

## Edge cases

## Accuracy

## Sources
