<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Line profile

A line profile lists the values of an image along a line, like a cut through a landscape. It shows how
fast the brightness rises and falls, which is hard to judge by eye.

## When to use it

- You want to see how a gradient or a vignetting runs across the image.
- You want to know how wide a filament, a halo or the wing of a star is. A profile across it answers
  that.
- You look for the place of a seam, for example in a mosaic.

For numbers over an area, use [Statistics](statistics.md). For the width of stars, use
[Star Measurement](star_measurement.md), which fits a profile to each star.

## In the program

The program has no window for line profiles. An assistant connected to the program can take one with
the tool `line_profile`; [Assistants](../user/assistants.md) describes how to connect one. Ask it, for
example, for the brightness from one corner of the image to the other, or across a filament at a
certain place.

The tool reads the open image without changing it. It uses the composite of all layers, without the
display stretch. It is refused as long as the program shows a reduced version of the image, until the
full image is ready.

The assistant can set:

| Argument | Values | Default | Meaning |
|---|---|---|---|
| `points` | 2 to 1000 pairs of $x$ and $y$ | | the line, or the corners of a path with bends |
| `width` | 0.01 to 200 pixels | 1 | width across the line over which each value is averaged |
| `spacing` | 0.01 to 1000000 pixels | 1 | distance of the samples along the line |
| `most_samples` | 2 to 10000 | 500 | most samples; a longer path gets a wider spacing |
| `selection` | on or off | off | read only pixels the selection of the image chooses |
| `cross_at` | distance from the start of the path, in pixels | | also take a second profile across the path at this place |
| `cross_length` | 0.01 to 1000000 pixels | 40 | length of this second profile |

`cross_length` without `cross_at` is refused. `width`, `spacing`, `most_samples` and `selection`
hold for the second profile too.

The answer has a row for each sample: its distance from the start, its position, the number of points
averaged, and the value of each channel. It also gives the length of the path and the spacing used.

## Method

1. The path is divided into equal steps from its start.
2. At each step several points are read across the path, and their values are averaged. A greater
   width lowers the noise, but it blurs structures that do not run at right angles to the path.
3. The value at a point between pixel centres is interpolated from the four nearest pixels.
4. A profile across the path is the profile of a second, straight line. It runs at right angles to
   the path, centred on it, from the left of the path to its right as you look along it on the screen.

## Mathematics

The centre of the top left pixel is at $(0.5, 0.5)$; $x$ counts to the right and $y$ downwards.

| Symbol | Meaning |
|---|---|
| $P_0, \dots, P_N$ | points of the path |
| $L$ | length of the path in pixels |
| $s_0$ | spacing asked for (`spacing`) |
| $s$ | spacing used |
| $K$ | most samples (`most_samples`) |
| $t_k$ | distance of sample $k$ from the start, $k = 0, 1, 2, \dots$ |
| $(d_x, d_y)$ | direction of the path at the sample, of length 1 |
| $B$ | width across the path (`width`) |
| $n$ | number of points read across the path |
| $a$ | number of the point across the path, from 0 to $n - 1$ |
| $o_a$ | distance of point $a$ from the path |
| $q$ | position of a point that is read |
| $W$, $H$ | width and height of the image in pixels |
| $u$, $v$ | position measured from the centre of the top left pixel |
| $i$, $j$ | column and row of a pixel, counted from 0 |
| $e$, $g$ | place between two columns and between two rows, from 0 to 1 |
| $I(i, j)$ | sample of one channel |
| $V(q)$ | interpolated value at $q$ |
| $A_k$ | set of the points counted at sample $k$ |
| $Y_k$ | value of the profile at sample $k$ |
| $D$ | length of the profile across the path (`cross_length`) |

### Samples along the path

$$
L = \sum_{r=1}^{N} \lvert P_r - P_{r-1} \rvert, \qquad t_k = k s \quad \text{while } k s \le L
$$

$$
s = \begin{cases}
s_0 & \lfloor L/s_0 \rfloor + 1 \le K \cr
\dfrac{L}{K - 1} & \text{otherwise}
\end{cases}
$$

Code: `engine/src/line_profile.cpp`, functions `segment_lengths` and `line_profile`.
Starbench's choice: the spacing is widened so that a long path gives at most $K$ samples.

The end of the path is a sample only if $L$ is a whole number of steps.

### Points across the path

$$
n = \lceil B \rceil, \qquad o_a = \left(a - \frac{n - 1}{2}\right) \frac{B}{n}
$$

$$
q = P(t_k) + o_a \thinspace (-d_y, d_x)
$$

Code: `engine/src/line_profile.cpp`, function `line_profile`.
Starbench's choice: with this spacing a width of 1 reads the path itself, and a width of 5 reads it and
two points on either side, one pixel apart.

$P(t_k)$ is the place on the path at the distance $t_k$. At a corner, the direction is that of the
segment that starts there.

### The value of a point

$$
u = \min(\max(q_x - 0.5, 0), W - 1), \qquad v = \min(\max(q_y - 0.5, 0), H - 1)
$$

With $i = \lfloor u \rfloor$, $j = \lfloor v \rfloor$, $e = u - i$ and $g = v - j$:

$$
V(q) = (1 - e)(1 - g) \thinspace I(i, j) + e(1 - g) \thinspace I(i + 1, j) + (1 - e) g \thinspace
I(i, j + 1) + e g \thinspace I(i + 1, j + 1)
$$

Code: `engine/src/line_profile.cpp`, function `interpolated`.
Starbench's choice: the code gives no reason for bilinear interpolation. Between the edge of the image
and the centres of its outer pixels, the limits on $u$ and $v$ give the values of the outer pixels.

### The value of a sample

$$
Y_k = \frac{1}{\lvert A_k \rvert} \sum_{q \in A_k} V(q)
$$

Code: `engine/src/line_profile.cpp`, function `line_profile`.
Starbench's choice: the plain mean over the width; the code gives no reason.

$A_k$ leaves out points outside the image, points whose interpolation gives a weight above 0 to a
sample that is NaN or infinite, and with `selection` points in a pixel that the selection does not
choose. A pixel is chosen if its weight is above 0, or below 1 if the selection is inverted. The
weight itself does not count in the mean.

### Across the path

The line of the second profile runs between the points

$$
P(t) + \frac{D}{2} (d_y, -d_x) \quad \text{and} \quad P(t) - \frac{D}{2} (d_y, -d_x)
$$

Code: `engine/src/line_profile.cpp`, function `cross_line`.
Starbench's derivation: with $y$ counted downwards, $(d_y, -d_x)$ points to the left of someone who
looks along the path.

$t$ is the argument `cross_at`. For a path to the right, the second profile runs from above to below.

## Edge cases, NaN and colour

- A sample where no point is counted has no value (`null`) and the count 0.
- If one channel has no value at a point, the point is left out for all channels.
- Every channel gets its own values. Nothing is combined into a luminance.
- A path whose points all coincide is refused, and so is a `cross_at` beyond the end of the path.
- With `selection`, an image without a selection, or with one that is switched off, is refused.
- On an image whose brightness is a plane, the values between the pixel centres are exact within 1e-6
  (`tests/line_profile_test.cpp`).

There is no GPU version; the CPU does the work.

## From the command line and Python

The command line and Python have no line profile. In Python you can read the samples of an image as a
NumPy array and take a row or a column from it.

## Sources

The rules on this page are Starbench's own. The code names no outside source.

## See also

- [Statistics](statistics.md): numbers over the image or a selection
- [Star Measurement and Aberration Inspector](star_measurement.md): width and shape of stars
- [Assistants](../user/assistants.md): how an assistant works with open images
