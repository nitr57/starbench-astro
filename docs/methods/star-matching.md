<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star matching

Used by: [Star Alignment](../procedures/star_alignment.md),
[Preprocessing](../procedures/preprocess.md),
[Channel alignment](../procedures/channel_alignment.md),
[Astronomy tools](../procedures/astronomy_tools.md),
[Plate Solve](../procedures/plate_solve.md) (in a form of its own)

Two frames of the same field show the same stars, but shifted, turned and perhaps a little larger or
smaller. Star matching finds out which star of one frame is which star of the other, and from these
pairs the transformation that lays one frame onto the other. It needs nothing but the two lists of
stars: no coordinates of the sky and no first guess.

## Symbols

| Symbol | Meaning |
|---|---|
| $p$, $q$ | position in the reference and in the frame, in pixels |
| $T$ | transformation that takes a point of the reference to the frame |
| $m_1 \ldots m_9$ | entries of the matrix of $T$, row by row |
| $a \ge b \ge c$ | sides of a triangle of stars, in pixels |
| $u$, $v$ | the two ratios that describe the form of a triangle |
| $\tau$ | parameter `scale_tolerance`: allowed difference in scale, 0 to 1, default 0.1 |
| $r$ | parameter `match_radius`: how close a star must be to its partner, 0.5 to 20 pixels, default 3 |
| $n_{\min}$ | parameter `minimum_pairs`: least number of pairs, 4 to 1000, default 6 |
| $z$, $z'$ | $p$ and $q$ as complex numbers $x + \mathrm{i} y$ |
| $g$, $t$ | turn and scale, and shift, as complex numbers |
| $n_p$ | number of reference stars whose image lies in the frame |
| $n_q$ | number of stars of the frame |
| $G$ | area of the frame in pixels |
| $E$ | number of pairs that chance alone makes on average |
| $C(E)$ | number of pairs that chance reaches with a probability of at most $10^{-6}$ |
| $n$ | number of pairs |
| $S$ | [signal to noise ratio](star-profiles.md#signal-to-noise-ratio-and-residual) of a star |
| $\sigma^2$ | variance of the position of a star along one axis |
| $w_i$ | weight of pair $i$ |
| $d_i$ | distance of pair $i$: from $T(p_i)$ to $q_i$ |
| $r'$ | radius for the next round of pairs |
| $Q_a$, $Q_p$ | weighted sum of the $d_i^2$ for the affine and for the projective transformation |

## The way to a transformation

The search has three stages. Triangles of stars suggest which stars could belong together. Each
suggestion is tried on all stars, and the best one must pair clearly more stars than chance would.
Then the transformation is fitted to all pairs.

The stars come from the [star measurement](star-profiles.md), brightest first. The registration of
frames takes at most the 2000 brightest of each list.

## Triangles

Shifting, turning, enlarging or mirroring a triangle does not change the ratios of its sides:

$$
u = \frac{b}{a}, \qquad v = \frac{c}{a}
$$

Code: `engine/src/frames/star_matching.cpp`, function `triangle_of`.
Source: [S1], in the form of [S2].

The corners are named by the side opposite them, so two matching triangles also tell which corner
belongs to which. The sense in which the named corners follow one another, clockwise or not, tells a
mirror image from the original.

All triangles of the 40 brightest stars of each list are formed, up to 9880. Left out are

- triangles with $c$ below 5 pixels, whose form depends too much on the errors of the positions,
- triangles with $a > 10 c$,
- triangles with two nearly equal sides ($a - b$ or $b - c$ below $0.01 a$), whose corners cannot be
  named safely.

A triangle of the frame matches one of the reference if $u$ and $v$ each differ by at most 0.005, if
the corners follow in the same sense (or `allow_mirrored` is on), and if the sizes agree:

$$
\frac{1}{1 + \tau} \le \frac{a_{\text{frame}}}{a_{\text{reference}}} \le 1 + \tau
$$

Code: `engine/src/frames/star_matching.cpp`, function `search`.
Source: [S1] for matching by the ratios and the votes below, [S2] for leaving out elongated
triangles; the values are Starbench's choice: the code gives no reason.

Each match gives one vote to each of its three pairs of corners. Stars that really belong together
collect many votes, chance pairs few.

## Suggestions and their test on all stars

The pairs with at least 2 votes are ranked, each star is used once, and the best 12 pairs are kept.
Every two of them whose reference stars lie at least 10 pixels apart suggest a transformation made
of a shift, a turn and a scale:

$$
z' = g z + t, \qquad g = \frac{z'_2 - z'_1}{z_2 - z_1}, \qquad t = z'_1 - g z_1
$$

Code: `engine/src/frames/star_matching.cpp`, functions `similarity_of` and `search`.
Starbench's derivation: from the form $z' = g z + t$, by putting in the two pairs. For a mirrored
frame $z$ is replaced by $x - \mathrm{i} y$.

Suggestions whose scale lies outside the range above are dropped. For each of the others the stars
of the reference are carried to the frame, and those with a star of the frame within $r$ are
counted. The suggestion with the most pairs wins.

Code: `engine/src/frames/star_matching.cpp`, functions `pair_stars` and `search`.
Source: [S3] for testing suggestions by the number of points that agree; the suggestions are the
ranked pairs and not random ones, which is Starbench's choice: the result is the same in every run.

## More pairs than chance

A wrong transformation also pairs some stars, those that happen to lie close to each other. With
many stars in the frame these can be a lot. So the winner is compared with the number that chance
makes on average:

$$
E = n_p \min\left(1, \frac{n_q \pi r^2}{G}\right)
$$

Code: `engine/src/frames/star_matching.cpp`, function `chance_pairs`.
Starbench's derivation: from stars spread evenly at random over the frame, as the share of the frame
that the circles of radius $r$ around its stars cover.

The number of chance pairs varies around $E$ like a Poisson count. $C(E)$ is the smallest number
$k \ge \lfloor E \rfloor$ with

$$
\sum_{j=k}^{\infty} \frac{E^j \mathrm{e}^{-E}}{j!} \le 10^{-6}
$$

Code: `engine/src/frames/star_matching.cpp`, function `pairs_beyond_chance`.
Starbench's choice: the winner is the best of up to about a hundred suggestions, so a number that
one suggestion reaches by chance once in a thousand times is reached by the winner far more often.

The winner is accepted if it has at least $n_{\min}$ pairs and

$$
n \ge 2 + \max\left(E + \max\left(6 \sqrt{E}, 4\right), \thinspace C(E)\right)
$$

Code: `engine/src/frames/star_matching.cpp`, function `significant`.
Starbench's choice: $\sqrt{E}$ is the standard deviation of a Poisson count; the 2 stands for the
two pairs that made the suggestion, which always agree.

| Chance pairs $E$ | 0.1 | 1 | 3 | 10 | 30 |
|---|---|---|---|---|---|
| Pairs needed | 7 | 12 | 17 | 31 | 65 |

## Frames that overlap only in part

Two panels of a mosaic often share only a strip. Few of the 40 brightest stars of one are among
those of the other, and hardly any triangle agrees. If the first search finds nothing and one of the
lists has more than 40 stars, a second search follows. It takes the 500 brightest stars of each list
and forms small triangles only: each star with every two of its 6 nearest neighbours. A star and its
neighbours mostly lie in the shared strip together.

Votes, suggestions and test are the same, with a stricter limit, since many more triangles are
tried:

$$
n' \ge \max\left(E + \max\left(7 \sqrt{E}, 5\right), \thinspace C(E)\right)
$$

Code: `engine/src/frames/star_matching.cpp`, functions `local_triangles_of`, `search` and
`match_stars`.
Source: [S2] for triangles of near neighbours; the limit is Starbench's choice: a small triangle
that matches by chance brings its neighbours along as pairs.

Here $n'$ counts the pairs without the two reference stars of the suggestion and without the 6
nearest neighbours of each. $n'$ must also reach $n_{\min}$. A frame that the first search matches
never reaches the second one.

## Fitting the transformation

With the winner as the start, pairs and transformation are improved in turns. Each star is now used
once, the closest pair first. Bright stars have better positions than faint ones, so they weigh
more:

$$
\sigma^2 = \left(\sqrt{\frac{2}{\pi}} \thinspace \frac{1}{S}\right)^2 + 0.02^2 + \sigma_{\text{sat}}^2,
\qquad w_i = \frac{1}{\sigma_{p,i}^2 + \sigma_{q,i}^2}
$$

Code: `engine/src/frames/star_matching.cpp`, functions `position_variance` and `match_stars`.
Starbench's derivation: the first term from the Gaussian profile on even noise, as the smallest
variance that any measurement of its centre can have (the Cramér-Rao bound). The 0.02 pixels for
what the profile and the pixels leave, and $\sigma_{\text{sat}} = 0.1$ pixels for saturated stars, 0
for the others, are Starbench's choice.

$\sigma_{p,i}^2$ and $\sigma_{q,i}^2$ are the variances of the two stars of the pair. The
transformation is the one with the smallest $\sum_i w_i d_i^2$, found with
[least squares](least-squares.md#normal-equations). After each fit the radius follows the scatter of
the pairs:

$$
r' = \min\left(\max\left(\frac{5 \operatorname{median}_i d_i}{\sqrt{2 \ln 2}}, 0.5\right), r\right)
$$

Code: `engine/src/frames/star_matching.cpp`, function `match_stars`.
Starbench's derivation: for errors that are normally distributed along both axes, the median
distance is $\sqrt{2 \ln 2}$ times the standard deviation along one axis. Five standard deviations,
and the limits, are Starbench's choice.

This is repeated until the pairs and the radius no longer change, 20 times at most. If fewer than
$n_{\min}$ pairs are left at the end, the frame has no match.

## Which model to take

$$
T(p) = \left(\frac{m_1 x + m_2 y + m_3}{m_7 x + m_8 y + m_9}, \thinspace
\frac{m_4 x + m_5 y + m_6}{m_7 x + m_8 y + m_9}\right), \qquad p = (x, y)
$$

Code: `engine/src/frames/star_matching.cpp`, function `apply`.
Starbench's choice: the code gives no reason.

| `model` | Free numbers | What it can do | Take it |
|---|---|---|---|
| `similarity` | 4 | shift, turn, one scale | for frames of the same optics without a noticeable refraction of the air |
| `affine` | 6 | also different scales along two directions, and a shear, as the refraction of the air causes them; parallel lines stay parallel | for frames of one night on one side of the meridian |
| `projective` (default) | 8 | also a perspective, such as that of a tilted sensor after a meridian flip | in all other cases |

One form of matrix holds all three models: for `similarity` and `affine` the last row of the matrix
is $(0, 0, 1)$.

The default is safe because it checks itself: the projective transformation is used only with at
least 20 pairs, and only if it fits the stars clearly better than the affine one:

$$
\frac{(Q_a - Q_p) / 2}{Q_p / (2 n - 8)} \ge 10
$$

Code: `engine/src/frames/star_matching.cpp`, function `match_stars`.
Source: [S4] for the comparison of two models by their sums of squares; the limits of 10 and of 20
pairs are Starbench's choice: without a perspective such an improvement happens by chance far less
often than once in a thousand frames.

If $Q_p$ is 0, it is enough that $Q_a$ is above 0. Otherwise the affine transformation is used, and
the result says so. What no matrix can describe,
such as the distortion of a lens, is left to the
[distortion spline](distortion-spline.md#pairs-matrix-and-spline-in-turns), if it is switched on and
at least 30 pairs were found.

## The form used by the plate solver

The [Plate Solve](../procedures/plate_solve.md) procedure matches the stars of an image with those
of a catalogue. It uses the same steps, but a catalogue is not a second frame: its brightnesses
differ, and the scale and the sense of the image may be unknown. So it has code and limits of its
own:

| | Frames | Plate solver |
|---|---|---|
| Tolerance of $u$ and $v$ | 0.005 | 0.006 |
| Least difference of two sides | $0.01 a$ | $0.015 a$ |
| Shortest side | 5 pixels | 5 pixels or 2 % of half the diagonal, whichever is larger; 8 pixels in the second search |
| Mirror images | only with `allow_mirrored` | always tried |
| Radius of a pair | `match_radius` | 0.4 % of half the diagonal, from 3 to 8 pixels |
| Second search | 500 stars, 6 neighbours | up to 1500 stars, 8 neighbours |
| Pairs needed | with $C(E)$, as above | $2 + E + \max(6 \sqrt{E}, 4)$, at least 8, without $C(E)$ and without the limit of 1 in $E$, in both searches |

Code: `engine/src/astrometry/triangle_match.cpp`, functions `triangles_of`, `neighbour_triangles_of`
and `propose_similarities`; `engine/src/astrometry/plate_solver.cpp`, functions `needed_pairs` and
`propose_dense`.

## Edge cases

- If a list has fewer than $n_{\min}$ stars, or no transformation passes, the frame is not
  registered. The message says which of the two it was, with the numbers behind it.
- A frame of another field, with trailed stars or behind clouds fails in the same way.
- A turn by any angle, 180 degrees included, needs no setting.
- A frame that differs in scale by more than `scale_tolerance` finds no match. Raise the tolerance
  for frames of another telescope or camera.
- A mirrored frame needs `allow_mirrored`. It is off because a mirrored frame mostly means a
  mistake.
- The window offers a `match_radius` from 0.5 pixels. The command line and Python accept every value
  above 0. The rule for $r'$ is made for 0.5 pixels and more.
- A signal to noise ratio of 0 or less counts as 1 for the weight.
- Reference stars whose image under $T$ is not finite are left out.

## Accuracy

The matching runs on the CPU. `tests/registration_test.cpp` checks on synthetic fields:

- Shifts, turns and scales from 0.97 to 1.03 in a field of 320 × 240 pixels: the transformation is
  within 0.06 pixels of the true one anywhere in the frame.
- With a third of the stars missing, half the exposure and more noise: within 0.1 pixels.
- Frames that share 33, 20 or 15 % of their area, turned by 180 degrees, and 15 % side by side:
  within 0.1 pixels in the shared part.
- Nine pairs of different fields of 400 stars each: no match.

## Sources

- [S1] E. J. Groth, "A pattern-matching algorithm for two-dimensional coordinate lists",
  Astronomical Journal 91 (1986), 1244-1248. Used for: matching triangles by the ratios of their
  sides, and the votes.
- [S2] F. G. Valdes, L. E. Campusano, J. D. Velasquez and P. B. Stetson, "FOCAS automatic catalog
  matching algorithms", Publications of the Astronomical Society of the Pacific 107 (1995),
  1119-1128. Used for: the form of the ratios, leaving out elongated triangles, and the triangles of
  near neighbours.
- [S3] M. A. Fischler and R. C. Bolles, "Random sample consensus", Communications of the ACM 24
  (1981), 381-395. Used for: testing suggestions by the number of points that agree.
- [S4] N. R. Draper and H. Smith, "Applied Regression Analysis", 3rd edition, Wiley, 1998. Used
  for: the comparison of two models by their sums of squares.
