<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Distortion spline

Used by: [Star Alignment](../procedures/star_alignment.md),
[Preprocessing](../procedures/preprocess.md),
[Channel alignment](../procedures/channel_alignment.md),
[Drizzle Integration](../procedures/drizzle_integration.md),
[The area all frames cover](../procedures/common_area.md),
[Registration record files](../formats/registration-record.md)

Optics bend the image a little, most of all towards the corners, and no single shift, turn, scale or
tilt of a frame can undo that. The distortion spline is a smooth surface that follows what the stars
still show after such a transformation, and Star Alignment adds it as a correction.

## Symbols

| Symbol | Meaning |
|---|---|
| $p = (x, y)$ | position in the reference frame, in pixels |
| $q$ | position in the frame that is aligned, in pixels |
| $T$ | the transformation by a matrix that is fitted first ([Star matching](star-matching.md)) |
| $\Delta_i$ | offset of pair $i$: position of the star in the frame minus the image of the reference star under $T$, one number for each axis |
| $\sigma_i^2$ | variance of the offset along one axis: the variances of the two star positions added |
| $n$ | number of nodes, at most 300 |
| $(c_x, c_y)$, $s$ | centre of the nodes and the root mean square of their distance from it, in pixels |
| $u$, $v$ | position scaled by $c_x$, $c_y$ and $s$ |
| $\nu_i$ | node $i$ as a point $(u_i, v_i)$ |
| $V_i$ | $\sigma_i^2$ divided by its mean over the nodes |
| $\varphi(r)$ | the function the spline is built from |
| $w_i$ | weight of node $i$, one number for each axis |
| $a_0$, $a_1$, $a_2$ | coefficients of the plane, one set for each axis |
| $K$, $A$ | matrices of the linear system: $K_{ij} = \varphi(\lvert \nu_i - \nu_j \rvert)$, and row $i$ of $A$ is $(1, u_i, v_i)$ |
| $\lambda$ | smoothing: 0 passes through every offset, a large value gives a plane |
| $d(p)$ | the correction, one number for each axis, in pixels |
| $e_0$, $e_\lambda$ | prediction error without the spline and with the smoothing $\lambda$ |
| $m$ | number of pairs that are not nodes |
| $\gamma_i$ | gain of pair $i$ from the spline |

## What it does and when to use it

The option **Distortion** (`distortion`) of Star Alignment switches the spline on. It helps where
frames are turned or shifted against each other and the optics distort the field, such as the edges
of a wide field: a star then lies in another part of the distortion in every frame.

The option is off by default. Of the presets of Preprocessing, only **Thorough** switches it on. The
reason is that the spline cannot tell a distortion from the shift that lopsided stars give the
measured positions, as coma or a tilted sensor makes them at the edges. A meridian flip turns this
shift round. On frames with very little noise the spline follows it across the flip as well, and the
stack gets no sharper. At a usual noise the test below leaves the matrix alone there. A test shows both on
stars with coma (`tests/star_alignment_test.cpp`).

The spline is kept only where the stars show that it helps. Otherwise the matrix stands alone, and
the result is the same as with the option off.

## The nodes

Every pair of stars gives an offset $\Delta_i = q_i - T(p_i)$. The spline needs at least 30 pairs. Up
to 300 pairs are all nodes. Of more, 300 are chosen, spread over the field: it is divided into
16 × 16 cells, and the cells give one pair each in turns, beginning with the pair of the smallest
variance. The other pairs are kept for a test at the end.

The positions are scaled, so that the smoothing means the same for every size of image:

$$
u = \frac{x - c_x}{s}, \qquad v = \frac{y - c_y}{s}, \qquad
s = \sqrt{\frac{1}{n}\sum_{i=1}^{n}\left((x_i - c_x)^2 + (y_i - c_y)^2\right)}
$$

Code: `engine/src/frames/distortion.cpp`, functions `choose_nodes` and `fit_distortion`.
Starbench's choice: with this scale the nodes have a root mean square distance of 1 from their
centre.

## The surface

The correction is a thin-plate spline for each axis: a plane plus one bump or dent for each node. It
is the shape a thin metal sheet takes when it is held at the nodes.

$$
d(p) = a_0 + a_1 u + a_2 v + \sum_{i=1}^{n} w_i \thinspace \varphi\left(\lvert (u, v) - \nu_i \rvert\right), \qquad
\varphi(r) = \begin{cases} r^2 \ln r & r > 0 \cr 0 & r = 0 \end{cases}
$$

Code: `engine/src/frames/distortion.cpp`, functions `displacement` and `kernel`.
Source: [S1], [S2].

Outside the rectangle around the nodes the spline is not continued. $p$ is moved to the nearest
point of that rectangle first, so a corner without stars gets the correction of the nearest edge.

## Fitting with smoothing

The offsets carry the noise of the star positions, so the surface does not pass through them. It
balances the misfit against the bending of the surface, and $\lambda$ sets the balance:

$$
\min_{w, a} \thinspace \sum_{i=1}^{n} \frac{\left(\Delta_i - d(p_i)\right)^2}{V_i} + \lambda \thinspace w^T K w
\qquad \text{subject to } A^T w = 0
$$

Code: `engine/src/frames/distortion.cpp`, function `fit`.
Source: [S3], chapter 2.

Under this condition $w^T K w$ is the energy that bends the surface, up to a constant factor. A pair
with a large variance counts less. The minimum is the solution of a linear system, which is what the
code solves, with $V$ as a diagonal matrix:

$$
(K + \lambda V) w + A a = \Delta, \qquad A^T w = 0
$$

Code: `engine/src/frames/distortion.cpp`, function `fit`.
Source: [S3], chapter 2.

The second equation is the condition. It keeps the bumps from repeating what the plane already does.
From the first one follows the misfit that remains at a node, $\Delta_i - d(p_i) = \lambda V_i w_i$.

## Choosing the smoothing

The smoothing is the one of the values 10, 1, 0.1, 0.01, 0.001, 0.0001 and 0.00001 that best predicts
pairs it has not seen. The nodes are divided into five groups. Each group is left out once, the
spline is fitted to the other four, and the error is measured on the group left out. With
$d_{-i}$ for the spline fitted without the group of pair $i$, summed over both axes:

$$
e_\lambda = \sum_{i=1}^{n} \frac{\lvert \Delta_i - d_{-i}(p_i) \rvert^2}{V_i}, \qquad
e_0 = \sum_{i=1}^{n} \frac{\lvert \Delta_i \rvert^2}{V_i}
$$

Code: `engine/src/frames/distortion.cpp`, function `fit_distortion`.
Source: [S3], chapter 4, for choosing $\lambda$ by cross-validation; the seven values and the five
groups are Starbench's choice: steps of ten are tried from the stiffest on.

The $\lambda$ with the smallest $e_\lambda$ is taken; of two equal ones, the larger. The spline is then
fitted to all nodes with it.

## When the spline is kept

Three tests decide, and all of them must be passed.

**It predicts better than no correction.** The matrix was fitted to all pairs and has taken what a
matrix can explain. A spline that follows only noise predicts unseen pairs worse than no correction. With the $\lambda$ taken:

$$
e_\lambda < 0.8 \thinspace e_0
$$

Code: `engine/src/frames/distortion.cpp`, function `fit_distortion`.
Starbench's choice: the gain has to be clear, not just measurable.

**It stays within what was measured.** The largest correction, looked for at the nodes and on a grid
of 17 × 17 points over their rectangle, may exceed the largest offset of a pair by no more than half a
pixel:

$$
\max_p \lvert d(p) \rvert \le \max_i \lvert \Delta_i \rvert + 0.5
$$

Code: `engine/src/frames/distortion.cpp`, function `fit_distortion`.
Starbench's choice: a surface that swings out further between the stars is not safe.

**Pairs that took no part gain from it.** This test is made if at least 30 pairs are not nodes. The
gain of such a pair is

$$
\gamma_i = \frac{\lvert \Delta_i \rvert^2 - \lvert \Delta_i - d(p_i) \rvert^2}{V_i}
$$

Code: `engine/src/frames/distortion.cpp`, function `fit_distortion`.
Starbench's choice: the gain compares the same pair without and with the spline.

Over the $m$ pairs that are not nodes, with the mean $\bar{\gamma}$, it has to hold that

$$
\bar{\gamma} > 3 \sqrt{\frac{1}{m(m - 1)}\sum_{i=1}^{m}(\gamma_i - \bar{\gamma})^2}
$$

Code: `engine/src/frames/distortion.cpp`, function `fit_distortion`.
Starbench's choice: the root is the standard error of the mean gain, and three of them are asked for.

## Pairs, matrix and spline in turns

With a spline, pairs can be found that the matrix alone missed, such as those in the corners. So the
steps repeat: pair the stars with the present transformation, fit the matrix to the pairs, fit the
spline to the offsets left. It ends when neither the pairs nor the radius in which they are searched
change any more, after ten rounds at the latest, or when a round finds no spline worth keeping. In
that case the transformation of the round before stands; in the first round that is the matrix
alone.

The whole transformation adds the correction to the image of the matrix:

$$
q = T(p) + d(p)
$$

Code: `engine/src/frames/star_matching.cpp`, functions `match_stars` and `apply`.
Starbench's derivation: from $\Delta_i = q_i - T(p_i)$, with the spline in place of the offset.

Star Alignment computes $d$ on a grid of 16 pixels and interpolates linearly in between.

## The way back

Drizzle Integration needs the position in the reference for a pixel of the frame. The matrix can be
inverted, the sum with the spline cannot. It is solved in steps, beginning with
$p_0 = T^{-1}(q)$:

$$
p_{k+1} = T^{-1}\left(q - d(p_k)\right)
$$

Code: `engine/src/frames/star_matching.cpp`, function `invert`.
Starbench's derivation: from $q = T(p) + d(p)$, solved for the $p$ inside $T$.

The steps end when $p$ moves by no more than $10^{-9}$ pixels.

Drizzle Integration does this at every 16th pixel of the frame along both axes. In between it
interpolates linearly what the spline adds to $T^{-1}(q)$. Where the edge of the rectangle around the
nodes crosses a cell of this grid, every point of the cell is solved in steps.

Code: `engine/src/frames/drizzle_geometry.cpp`, functions `FrameToReference` and `correction`.

## Edge cases

- **Fewer than 30 pairs:** no spline.
- **Nodes that all lie on one point, variances that are all 0, or a system without a solution:** no
  spline.
- **The way back does not settle within 50 rounds:** at a point of the grid of 16 pixels Drizzle
  Integration reports an error for the frame. Between these points it takes the interpolated value.
- **Channels aligned separately:** the correction is scaled with the scale of the channel.

## Accuracy

The report of Star Alignment gives the scatter of the pairs with and without the spline.
`tests/star_alignment_test.cpp` checks the method on synthetic frames:

- With a cubic distortion of up to about 1.8 pixels and a turn by 179.3 degrees, the matrix alone is
  more than 0.4 pixels off the true map at the worst point. With the spline it is less than 0.08
  pixels at the worst point and less than 0.03 as a root mean square.
- Between frames without a distortion no spline is kept, and the result is the same bit for bit on
  the CPU as with the option off.
- The way there and back returns to the same point within $10^{-7}$ pixels.

The spline is computed on the CPU only.

## Sources

- [S1] J. Duchon, "Splines minimizing rotation-invariant semi-norms in Sobolev spaces", Constructive
  Theory of Functions of Several Variables, Lecture Notes in Mathematics 571, 1977. Used for: the
  thin-plate spline.
- [S2] F. L. Bookstein, "Principal warps: thin-plate splines and the decomposition of deformations",
  IEEE Transactions on Pattern Analysis and Machine Intelligence 11, 1989, 567-585. Used for: the
  thin-plate spline as a correction of positions.
- [S3] G. Wahba, "Spline Models for Observational Data", SIAM 1990. Used for: smoothing (chapter 2)
  and cross-validation (chapter 4).
