<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Geometric transforms

Used by: [Crop](../processes/crop.md),
[Rotate](../processes/rotate.md),
[Resample](../processes/resample.md),
[Layers and masks](../user/layers-and-masks.md),
[Export](../formats/export.md),
[Drizzle Integration](../procedures/drizzle_integration.md),
[The area all frames cover](../procedures/common_area.md) (for the crop)

A geometric transform puts the pixels of an image in a new place: it crops, turns, mirrors or scales
them. Crop, Rotate and Resample turn their parameters into the same kind of plan and share the code
that carries it out, so pixels, header and colour filter pattern follow one set of rules.

## Symbols

| Symbol | Meaning |
|---|---|
| $W$, $H$ | width and height of the image in pixels |
| $W'$, $H'$ | width and height of the result in pixels |
| $q$ | a point of the image |
| $p$ | the point of the result that shows $q$ |
| $M$, $o$ | matrix and offset of the map from the result to the image |
| $c$, $c'$ | fixed point in the image and the point of the result where it lies |
| $\alpha$ | angle of a turn |
| $R(\alpha)$ | matrix of a turn by $\alpha$ |
| $z$ | scale, 1 for the size as it is |
| $F$ | mirror matrix: 1 or $-1$ on the diagonal, 0 elsewhere |
| $\delta_x$, $\delta_y$ | reduction: how many image pixels a result pixel spans along the columns and the rows of the image |
| $n$ | whole factor of an integer reduction or enlargement, the parameter `factor` of Resample |
| $v(i, j)$, $v'(i, j)$ | sample in column $i$ and row $j$ of the image and of the result |
| $S$, $d$ | scales and shift of a layer transform |
| $\operatorname{round}(a)$ | $\lfloor a + 1/2 \rfloor$ |

## Coordinates and the map

$x$ points to the right and $y$ down. Pixel $(i, j)$ is the square from $(i, j)$ to
$(i + 1, j + 1)$, and its value belongs to its centre $(i + 1/2, j + 1/2)$. FITS counts the same
point as $(x + 1/2, y + 1/2)$.

Each transform is an affine map. It is used backwards: for every pixel of the result, the map says
which point of the image it shows.

$$
q = M p + o, \qquad p = \left(i + \tfrac{1}{2}, j + \tfrac{1}{2}\right)
$$

Code: `engine/include/starbench/geometry.h`, types `PixelMap` and `GeometryPlan`;
`engine/src/processes/geometry.cpp`, function `interpolate_samples`.
Source: [S1].

This way every pixel of the result gets exactly one value, and no gaps appear.

## The maps of the processes

**Rotate** turns the image about its centre $c = (W/2, H/2)$, which stays at the centre
$c' = (W'/2, H'/2)$ of the result:

$$
p = c' + R(\alpha)(q - c), \qquad
R(\alpha) = \begin{pmatrix} \cos\alpha & \sin\alpha \cr -\sin\alpha & \cos\alpha \end{pmatrix}
$$

Code: `engine/src/processes/rotate.cpp`, function `rotate_plan`.
Starbench's derivation: from the turn of a plane about a point, with $y$ pointing down.

$\alpha$ is the parameter `angle` in degrees. A positive angle turns the picture anticlockwise as it
is shown. With the canvas on **Keep**, the result has the size of the image. With **Expand**, it is
the bounding box of the turned image:

$$
W' = \operatorname{round}(W\lvert\cos\alpha\rvert + H\lvert\sin\alpha\rvert), \qquad
H' = \operatorname{round}(W\lvert\sin\alpha\rvert + H\lvert\cos\alpha\rvert)
$$

Code: `engine/src/processes/rotate.cpp`, function `rotate_plan`.
Starbench's derivation: from the map above, applied to the four corners of the image.

**Resample** covers the same field with another number of pixels. The edges of the result lie on the
edges of the image:

$$
q = \left(\frac{W}{W'} p_x, \frac{H}{H'} p_y\right)
$$

Code: `engine/src/processes/resample.cpp`, function `resample_plan`.
Starbench's choice: the map uses $W/W'$ and not the reciprocal of the scale, so that rounding the
size to whole pixels neither loses nor repeats a part of the image.

With a scale, $W' = \max(1, \operatorname{round}(W z))$ and $H'$ alike, where $z$ is the parameter
`scale` divided by 100. If only a width or a height is given, the other side follows in proportion
and is rounded in the same way.

**Crop** in the mode for a turned rectangle turns, scales and cuts in one step, so that the pixels
are computed only once. $c$ is the centre of the rectangle on the image, $\alpha$ its angle and $z$
the scale of the result:

$$
q = c + \frac{1}{z} R(\alpha) F \left(p - \left(\frac{W'}{2}, \frac{H'}{2}\right)\right)
$$

Code: `engine/src/processes/crop.cpp`, function `turned_plan`.
Starbench's derivation: from the turned rectangle, whose sides point along the columns of
$R(\alpha)$, with the mirror image and the scale put before the turn.

The parameters are `centre_x` and `centre_y` for $c$, `angle` for $\alpha$, `scale` divided by 100
for $z$, and `flip_horizontal` and `flip_vertical` for the signs in $F$. $W'$ and $H'$ are the sides
of the rectangle times $z$, rounded. A positive angle turns the rectangle anticlockwise on the
image. The result shows the rectangle upright, so the picture turns the other way. The other modes of Crop only move the image by whole pixels.

## Layer transforms

Moving and transforming a layer has a map of its own. The document keeps its size. A point $q$ of
the layer lands at

$$
p = c + R(-\alpha) S (q - c) + d, \qquad
S = \begin{pmatrix} z_x & 0 \cr 0 & z_y \end{pmatrix}
$$

Code: `engine/src/document/layer_transform.cpp`, type `Mapping`.
Source: [S1], through the map described in `engine/include/starbench/layer_transform.h`.

The layer is first scaled about the point $c$, then turned about it, then moved by $d$. A negative
scale mirrors it. **A positive angle turns a layer clockwise**, against the direction of Rotate; that
is why $R(-\alpha)$ stands here. $c$ is the centre of the image unless another point is
chosen.

A pixel of the result that the moved layer covers only in part has a coverage: the share of its area
that lies inside the outline of the layer. Above the bottom layer the coverage goes into the
layer's mask, so that the layers below show through. The bottom layer without a mask is mixed with
black by it.

## How the pixels are computed

**Copies.** If the map changes no scale and takes every pixel centre to a pixel centre, the samples
are copied and nothing is computed. Crops by whole pixels, the quarter and half turns of Rotate and
mirror images are copies, whatever the interpolation. A quarter or half turn of a rectangle in Crop,
or of a layer about a chosen point, is a copy only if the pixels fall on pixels. In an image where
$W - H$ is odd, a quarter turn on a kept canvas would land between the pixels. It is therefore read
half a pixel further up and to the left, so that it copies as well. Turned anticlockwise, the
picture then lies half a pixel further right and up, turned clockwise half a pixel further left and
down. A layer turned about its centre gets a pivot of whole pixels for the same reason.

**Interpolation.** Every other map interpolates, by the rules on the page
[Interpolation](interpolation.md). The kernel is widened by the reduction, which is the length of
the rows of $M$:

$$
\delta_x = \sqrt{M_{11}^2 + M_{12}^2}, \qquad \delta_y = \sqrt{M_{21}^2 + M_{22}^2}
$$

Code: `engine/src/processes/geometry.cpp`, function `finish_plan`.
Source: [S1].

With the interpolation on **Automatic** (`auto`), Crop, Rotate and Resample choose the kernel by the
larger of the two:

$$
\text{kernel} = \begin{cases}
\text{Lanczos-3} & \max(\delta_x, \delta_y) < 2 \cr
\text{Mitchell-Netravali} & \max(\delta_x, \delta_y) \ge 2
\end{cases}
$$

Code: `engine/src/processes/geometry.cpp`, functions `automatic_kernel` and `finish_plan`.
Starbench's choice: Lanczos-3 is the sharpest while the scale changes little; from a reduction to
half the size on, Mitchell-Netravali keeps the noise from turning into coarse grain.

The interpolation works on the values as they are stored. On linear data the mean of neighbouring
pixels is the mean of their light. On stretched data it is the mean of the stretched values.

**Integer reduction** of Resample combines each block of $n \times n$ pixels into one:

$$
v'(i, j) = \operatorname{stat}\lbrace v(k, l) : ni \le k < n(i + 1), \thinspace nj \le l < n(j + 1), \thinspace v(k, l) \thinspace \text{finite} \rbrace
$$

Code: `engine/src/processes/geometry.cpp`, function `bin_samples`.
Starbench's choice: samples without a value are left out, so a dead pixel does not make a hole.

$\operatorname{stat}$ is the parameter `statistic`: the average, the median, the minimum or the
maximum. For an even number of samples the median is the mean of the two in the middle. Columns and
rows at the right and bottom edge that do not fill a block are left out:
$W' = \lfloor W/n \rfloor$ and $H' = \lfloor H/n \rfloor$.

**Integer enlargement** repeats each pixel $n \times n$ times:

$$
v'(i, j) = v\left(\lfloor i/n \rfloor, \lfloor j/n \rfloor\right)
$$

Code: `engine/src/processes/geometry.cpp`, function `replicate_samples`.
Starbench's choice: no new values are made, and an integer reduction by the average or the median
gives the image back.

## Rings and the light of stars

Bicubic, Mitchell-Netravali and Lanczos are held within the range of the samples they use, which
keeps dark rings away from stars. The light this changes is given back to the pixels near by, as
described on the page [Compensated clamp](compensated-clamp.md). There is no ringing limit here as in
Star Alignment; the range is that of all samples used. Masks and the selection are only limited.

## Outside the image

A result pixel whose source point lies outside the image takes the fill of Crop or Rotate, the
parameter `fill`: black, a colour, or no value (NaN). With a colour, a channel beyond the third takes
the value of the third. The fill is never mixed with the border of the image. In a document with
layers, masks and the selection get 0 there.

## What happens to the header

These rules hold for Crop, Rotate and Resample.

- **Astrometric solution.** A map that only moves the image shifts `CRPIX1` and `CRPIX2`, whatever
  the projection. Any other map transforms the solution with its distortion polynomials
  ([World coordinates](world-coordinates.md)). World coordinates that cannot be read as a solution
  are removed with a message.
- **Pixel size.** `XPIXSZ`, `YPIXSZ`, `PIXSIZE1` and `PIXSIZE2` are multiplied by the size of a
  result pixel in image pixels along their axis. A quarter turn exchanges the two axes. For any
  other turn both axes take the side of a square of the same area:

$$
\text{size} = \sqrt{\lvert \det M \rvert}
$$

Code: `engine/src/processes/geometry.cpp`, function `scale_pixel_keywords`.
Starbench's derivation: from the area $\lvert \det M \rvert$ that a pixel of the result covers in the
image.

- **Pixel scale.** `PIXSCALE` and `SCALE` are multiplied by the same number. If the pixels of the
  result are not square, one number no longer describes them, and the keywords are removed with a
  message. Pixels count as square if they differ from squares only because the width and the height were
  each rounded to whole pixels. The number is then $\sqrt{\lvert \det M \rvert}$. That is so if one
  scale $f$ gives both sides: with the width $w$ and the height $h$ of the image and $w'$ and $h'$ of
  the result,

$$
\left\lvert \frac{w'}{w} - \frac{h'}{h} \right\rvert \le \frac{1}{2w} + \frac{1}{2h}
$$

Code: `engine/src/processes/geometry.cpp`, function `rounded_from_one_scale`.
Starbench's derivation: $w'$ is the rounded $f w$ if $f$ lies within $1/(2w)$ of $w'/w$, and $h'$ the
rounded $f h$ if it lies within $1/(2h)$ of $h'/h$; some $f$ does both if the two ranges meet.

- **Flux calibration.** The zero points and `FLUXPSCL` follow the area of a pixel
  ([Flux scale](flux-scale.md#when-the-image-is-resampled)).
- **Binning.** `XBINNING` and `YBINNING` are multiplied by $n$, by an integer reduction only.
- **Raw data of a colour filter array.** A copy moves the pattern in `BAYERPAT` with the pixels.
  Where the pattern changes, it is written as it starts at the new top left corner, and `XBAYROFF`
  and `YBAYROFF` are removed. Everything that would mix or repeat pixels is refused with a message
  that says to debayer first. A pattern that is not 2 × 2 is refused as well, unless the image is only
  cut at its right and bottom edges.
- **The area all frames cover.** Its record moves with maps that keep rows and columns upright and
  is removed by any other ([The area all frames cover](../procedures/common_area.md)).

Drizzle Integration uses the same rules for the astrometric solution, the pixel size, the pixel
scale and the area all frames cover when it writes its result.

A layer transform moves the astrometric solution only if the layer is the only one with pixels.
Otherwise the solution is removed, because it would fit some layers and not others.

## Edge cases

- **Samples without a value** (NaN or infinite) count as unknown in Crop, Rotate and Resample. The
  result is NaN only where the pixel that holds the source point has no finite value. Nearest
  neighbour copies the sample as it is, an infinity too. An integer reduction gives NaN for a block
  without a finite sample.
- **Angles that are a multiple of 90 degrees** use sines and cosines of exactly 0, 1 and $-1$.
- **An image smaller than one block** is refused by the integer reduction.
- **A result with a side above 1,000,000 pixels** is refused.

## Accuracy

Copies and integer enlargements keep every sample bit for bit on the CPU. Interpolated values are
computed in double precision and rounded to 32-bit floats. The result does not depend on the number
of threads. The transforms run on the CPU only.

`tests/geometry_test.cpp` checks on synthetic images:

- A turn by 17.3 degrees and back returns smooth features within 0.3 % of their amplitude with
  Lanczos and bicubic, and within 2 % with bilinear. This is judged on a disc that stays inside the
  image in both turns.
- Resampling to between 25 % and 173 % keeps the mean of an image with stars within 0.2 %, and an
  enlargement to twice the size keeps the light of each star within 1 %.
- Detail finer than the new pixels is averaged away: in a pattern of ever finer rings reduced to a
  quarter, every kernel leaves less than 4 % of the amplitude (root mean square) from about 1.6 times
  the new limit on. Nearest neighbour leaves more than 40 %.
- The centres of stars land within 0.03 pixels of the place the map gives.
- An astrometric solution with a distortion of the third order gives the moved positions within
  $10^{-6}$ pixels.

## Sources

- [S1] P. S. Heckbert, "Fundamentals of Texture Mapping and Image Warping", Master's thesis,
  University of California, Berkeley, 1989. Used for: computing each result pixel from its source
  point, and widening the kernel where the image is reduced.
