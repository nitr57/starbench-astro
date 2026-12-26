<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Line Profile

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

Process › Information › Line Profile opens the window. You can also drag its row from the process list
onto an image. The window shows a curve for each channel along one straight line, which you draw on
the image. It changes nothing in the image.

### Draw the line

1. Press **Draw on Image**. The pointer over the image becomes a cross.
2. Drag with the left mouse button from the start of the line to its end. When you release the button,
   the line is drawn and measured.

A click without a drag draws nothing. Esc during the drag brings back the line that was there. Esc
without a drag, or a click on the button, ends the drawing. It also ends when the window goes to
another image.

The start of the line has a round handle, the end a square one. Drag a handle to move that end. Drag
the line between them to move the whole line; its length and direction stay. Esc takes a drag back.
This works with every tool, for a press within a few screen pixels of the line. Everywhere else the
image and its tool work as usual.

You can always zoom with the wheel and pan with the middle mouse button. Over the line, and while you
draw, the left button pans too while you hold Space. Beside the line this works only if your last click
was on the image. After a click in the Line Profile window, a tool such as the brush paints although
you hold Space. Pan with the middle button then, or click on the title of the image first.

The fields **Start x**, **Start y**, **End x** and **End y** show the ends in pixels, to a tenth of a
pixel, and you can type them. The centre of the top left pixel is at 0.5, 0.5. An end may lie outside
the image, by at most the width or height of the image. Without a line the fields show 0. The first
number you change makes a line, so set all four before you read the curve.

Only one window at a time draws or picks on an image: **Draw on Image** switches off **Pick on Image**
of Halo Removal and Colour Ranges, and they switch it off.

### Read the curve

The plot shows the values upwards and the distance from the start of the line to the right. There is
one sample per pixel from the start of the line. A line longer than about 10,000 pixels gets 10,000
samples, spaced wider. The last sample can lie just before the end of the line. The axis of the values
covers the values that occur and need not start at 0.

Where there is no value, the curve has a gap. That is the case outside the image and where the image
holds no numbers. A gap never stands for the value 0.

Move the pointer over the plot to read a sample. The line below the plot shows its distance, its
position and the values, and a ring on the image marks the place. With the keyboard, go to the plot
with Tab. Left and Right move by one sample, Home and End go to the ends.

**Width** sets how wide the line is measured, from 0.01 to 200 pixels. Each value is the mean across
that width. Up to a width of 1, the line itself is read. A wider line has less noise. It blurs what
does not run at right angles to the line, so draw the line straight across a filament or a seam.

**Distance in** chooses pixels or arcseconds. Arcseconds need an astrometric solution, which
[Plate Solve](plate_solve.md) finds; without one the choice is disabled. One scale is used for the
whole image. It is an approximation, because the scale of a real image changes a little over the field.

### What is measured

The window measures all visible layers together, without the display stretch. It does not measure the
preview of a process. While a preview is shown, the window says so. After each step and each undo it
measures again. While it computes, the old curve stays; if that takes noticeably long, the curve is
dimmed.

During a preview of a process that can change the size of the image, such as Crop or Rotate, and during
Free Transform, the line and the drawing wait, because the image is shown in other coordinates.

### Several images

**Image** chooses the active image or one certain open image. Each image has its own line. Only the
image that is measured shows its line, and only while the window is open and not minimised.

A line belongs to the size the image had. After a crop or a resampling the line is put away, and the
window says why. Undo or redo to that size brings it back. A mirror image keeps the size, so the line
stays at its coordinates and lies on other parts of the picture.

When you close the window, all lines are forgotten. A line is never saved with the image or in a
project. The window keeps the width and the unit for the next time.

### Copy and save the values

**Copy** puts the values on the clipboard as a table with tabs. **Save as CSV...** writes them to a
file. The file starts with lines that name the image, its file, if it has one, without the folder, the
ends of the line, the width, the spacing and the length, and for a solved image the scale. Each row
then holds the distance in pixels, for a solved image also in arcseconds, then $x$, $y$, the number of
points averaged and the value of each channel. A missing value is `nan`, and its number of points is 0.
The names of the columns are English in every language. While a change is still being measured, **Copy**
and **Save as CSV...** do nothing, and the window says so.

### Limits

The window measures one straight line at a time. It has no bends, no second line across, no selection
and no fit. For a path with bends or a profile across it, use an assistant, the command line or Python.
Only an assistant can use a selection.

### With an assistant

An assistant connected to the program can take a profile with the tool `line_profile`;
[Assistants](../user/assistants.md) describes how to connect one. The tool reads the same image as the
window and changes nothing. It is refused as long as the program shows a reduced version of the image,
until the full image is ready.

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

The [command line](../cli.md#line-profile) reads the values of an image file along a path and prints a
table. `--csv` writes the profile to a file instead. `--cross-at` adds a profile at right angles to the
path and `--cross-csv` writes it to a second file.

```sh
starbench-cli line-profile m31.xisf --points "10.5,20.5; 100.5,20.5; 100.5,80.5" \
    --width 5 --cross-at 90 --csv path.csv --cross-csv cross.csv
```

Here the second profile crosses the path at its bend, 90 pixels from the start. With an
astrometric solution the CSV files also give distances in arcseconds. They are approximate,
because one pixel scale is used for the whole image.

In [Python](../python.md#line-profiles), the distances, positions, counts and values are
NumPy arrays. The following reads the same path and prints the first channel of each profile.

```python
import starbench

image = starbench.load_image("m31.xisf", as_stored=True)
profile = starbench.line_profile(image, [(10.5, 20.5), (100.5, 20.5), (100.5, 80.5)],
                                 width=5, cross_at=90)
print(profile["distances"], profile["values"][:, 0])
print(profile["cross"]["values"][:, 0])
```

Neither interface uses a selection. Where no point is counted, the table shows `-`, the CSV
file holds `nan` and the Python values are NaN.

## Sources

The rules on this page are Starbench's own. The code names no outside source.

## See also

- [Statistics](statistics.md): numbers over the image or a selection
- [Star Measurement and Aberration Inspector](star_measurement.md): width and shape of stars
- [Assistants](../user/assistants.md): how an assistant works with open images
