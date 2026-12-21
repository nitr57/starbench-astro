<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star matching

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Registering frames

<!-- MOVED FROM docs/architecture.md 4517-4557 -->

**Matching** (`engine/src/frames/star_matching.cpp`) uses triangles (E. J. Groth, AJ 91, 1986, in
the form of F. G. Valdes et al., PASP 107, 1995). Every triangle of the 40 brightest stars of each
list with sides a >= b >= c has the invariants u = b / a and v = c / a, which a shift, a rotation, a
scale or a mirror image do not change; its vertices are named by the side opposite them, and the
sign of its orientation tells a mirror image apart. Triangles whose shortest side is below 5
pixels (whose shape the position errors change too much) or whose longest side is more than 10
times the shortest are left out, and so are those with two nearly equal sides, whose vertex order
is not defined. Two triangles match if u and v agree within 0.005, their orientations agree
(unless `allow_mirrored`) and their sizes agree within `scale_tolerance` (0.1, that is 1/1.1 to
1.1); each match gives a vote to the three pairs of vertices. 40 stars give 9880 triangles, and
the vote takes milliseconds. Every two of the 12 pairs with
the most votes (at least 2), at least 10 pixels apart, propose a similarity, also mirrored with
`allow_mirrored`, and each is verified on all stars: the reference stars whose image lies within
`match_radius` (3 pixels) of a star of the frame (a consensus test, M. A. Fischler and R. C.
Bolles, Communications of the ACM 24, 1981, over ranked rather than random hypotheses). The
proposal with the most pairs wins if it has at least `minimum_pairs` (6) and clearly more than
chance: a wrong transformation still pairs the stars that happen to lie close, on average E =
n_inside x n_frame x pi r^2 / area of the frame, besides the two pairs that proposed it, so the
winner must pair at least 2 + E + max(6 sqrt(E), 4). E is the mean of a Poisson count; the limit
keeps the chance that a wrong proposal passes below about 2e-4 for any E (for E = 1 a Poisson
count reaches 7 with a probability of 8e-5), and further below for larger E. Frames of another
part of the sky (synthetic, four fields) paired at most 9 stars where E was 2.6 to 3.6 and the
limit 15 to 17; true matches pair more than 60 stars in the tests and about 1900 on real frames.

When no proposal passes and either list has more than 40 stars, a second search follows: frames
that overlap only partly, such as mosaic panels, share few of their 40 brightest stars, so their
triangles rarely agree. The second search takes the 500 brightest stars of each list and forms
local triangles, each star with every two of its 6 nearest neighbours (the triangles of the
Valdes form, which tolerate a small overlap because a star and its neighbours lie in it
together), and votes, proposes and verifies as above. Its many more triangles verify more
proposals, so the winner must stand further above chance: the pairs counted leave out the two
proposing stars and their 6 nearest neighbours each (whose pairing the proposal brings along),
and the count must reach E + max(7 sqrt(E), 5). On synthetic fields of 1000 to 3000 stars it
registers frames turned by 180 degrees that overlap the reference by 33, 20, 15 and 10 % (0.01 to
0.03 pixels from the true map), where the first search found frames below about 33 % none; in
7000 trials of random lists of 20 to 2000 stars against each other it accepted none, as the first
search alone. A frame the first search matches never reaches the second, so its result is the
same bit for bit; a frame of another part of the sky costs the second search too (tens of
milliseconds) before it fails. The message of a failure names too little overlap as a cause.
A 180 degree turn and any other angle are alike for the triangles; a mirror image costs nothing
extra but is off by default because a mirrored frame almost always means a mistake.

## Edge cases

## Accuracy

## Sources
