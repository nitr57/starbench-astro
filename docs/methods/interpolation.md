<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Interpolation

Used by: [Star Alignment](../procedures/star_alignment.md),
[Channel alignment](../procedures/channel_alignment.md),
[Preprocessing](../procedures/preprocess.md),
[Drizzle Integration](../procedures/drizzle_integration.md),
[Astronomy tools](../procedures/astronomy_tools.md),
[Reproject to Sky Grid](../processes/sky_grid_reprojection.md),
[Gradient Removal by Reference](../processes/reference_gradient_removal.md),
[Crop](../processes/crop.md),
[Rotate](../processes/rotate.md),
[Resample](../processes/resample.md),
[Layers and masks](../user/layers-and-masks.md),
[Export](../formats/export.md)

Interpolation computes the value of an image at a point that is not the centre of a pixel. Every
part of Starbench that moves, turns or scales pixels needs it, and all of them follow the rules on
this page.

## Symbols

| Symbol | Meaning |
|---|---|
| $q$ | source point: the point of the source image that the centre of a result pixel shows |
| $x$ | position of the source point along one axis, counted so that sample $i$ lies at $x = i$ |
| $i$, $j$ | column and row of a sample of the source image |
| $v_{ij}$ | the sample in column $i$ and row $j$ |
| $N$ | number of samples along one axis |
| $k(t)$ | the kernel: the weight of a sample at the distance $t$ from the source point |
| $r$ | radius of the kernel: $k(t) = 0$ for $\lvert t \rvert \ge r$ |
| $m$ | number of lobes of a Lanczos kernel, 3 or 4 |
| $D$ | derivative of the source point by the position in the result, a matrix of two rows, one for each axis of the source image |
| $f$ | widening of the kernel along one axis of the source image, at least 1; $f_x$ along the columns, $f_y$ along the rows |
| $a_i$, $b_j$ | weights of the columns and of the rows; each set has the sum 1 |
| $u$ | the interpolated value before it is limited |
| $s_{lo}$, $s_{hi}$ | lowest and highest of the samples that enter $u$ |
| $n_{lo}$, $n_{hi}$ | lowest and highest of the samples nearest to the source point |
| $g$ | number of nearest samples on each side of the source point along one axis |
| $\rho$ | ringing limit, from 0 to 1; the parameter `ringing_limit` |

## Pixels and source points

A pixel is a square. Pixel $(i, j)$ reaches from $(i, j)$ to $(i + 1, j + 1)$, with $y$ pointing
down, and its value belongs to its centre $(i + 1/2, j + 1/2)$. Each result pixel takes the value of
the source image at the point $q$ that its own centre shows; the pages of the processes say how $q$
is found. Along one axis the position among the samples is

$$
x = q - \frac{1}{2}
$$

Code: `engine/src/sampling/interpolation.h`, function `axis_taps`;
`engine/src/processes/geometry.cpp`, function `kernel_taps`.
Starbench's derivation: from the centre of pixel $i$ at $i + 1/2$, solved for $i$.

## The kernels

The kernel says how much a sample counts, by its distance from the source point. Which kernels are
offered depends on the tool:

| Interpolation | Identifier | Radius | Offered by |
|---|---|---|---|
| Nearest neighbour | `nearest` | | all |
| Bilinear | `bilinear` | 1 | all |
| Bicubic | `bicubic` | 2 | all |
| Lanczos-3 | `lanczos3` | 3 | all |
| Cubic B-spline | `bspline` | 2 | Crop, Rotate, Resample |
| Mitchell-Netravali | `mitchell` | 2 | Crop, Rotate, Resample |
| Lanczos-4 | `lanczos4` | 4 | Crop, Rotate, Resample |

"All" are the tools with a choice of interpolation: Star Alignment, Reproject to Sky Grid, the
layer transforms, Crop, Rotate and Resample. The first result of Drizzle Integration always takes
Lanczos-3, Gradient Removal by Reference always takes bilinear, and an export to a smaller or larger
size takes the automatic choice of Resample.

**Nearest neighbour** has no weights. It takes the sample of the pixel that contains $q$, column
$\lfloor q_x \rfloor$ and row $\lfloor q_y \rfloor$, unchanged.

**Bilinear** falls in a straight line to 0 at the next sample:

$$
k(t) = \begin{cases}
1 - \lvert t \rvert & \lvert t \rvert < 1 \cr
0 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/sampling/interpolation.h`, function `kernel`;
`engine/src/processes/geometry.cpp`, function `kernel_weight`.
Starbench's derivation: from linear interpolation between the two nearest samples, whose weights are
$1 - \lvert t \rvert$ each.

**Bicubic** is the cubic convolution kernel with the constant $-1/2$:

$$
k(t) = \begin{cases}
\frac{3}{2}\lvert t \rvert^3 - \frac{5}{2}\lvert t \rvert^2 + 1 & \lvert t \rvert \le 1 \cr
-\frac{1}{2}\lvert t \rvert^3 + \frac{5}{2}\lvert t \rvert^2 - 4\lvert t \rvert + 2 & 1 < \lvert t \rvert < 2 \cr
0 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/sampling/interpolation.h`, function `kernel`;
`engine/src/processes/geometry.cpp`, function `kernel_weight`.
Source: [S1].

**Lanczos** is the sinc function under a window that is a wider sinc function. $m$ is 3 for
Lanczos-3 and 4 for Lanczos-4:

$$
k(t) = \begin{cases}
1 & t = 0 \cr
\dfrac{m \sin(\pi t) \sin(\pi t / m)}{(\pi t)^2} & 0 < \lvert t \rvert < m \cr
0 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/sampling/interpolation.h`, function `kernel`;
`engine/src/processes/geometry.cpp`, function `lanczos`.
Source: [S2] for the window; [S3] for the form with three lobes and normalised weights.

Where frames are resampled onto a reference, the two sines of Lanczos-3 come from a polynomial of 11 terms,
the beginning of the Taylor series of $\sin(\pi r)$ for $\lvert r \rvert \le 1/2$. Processors and GPU
devices compute it with the same bits, which the sine functions of their libraries do not promise. It is
within 4 units in the last place of a 64-bit number:

$$
\sin(\pi r) \approx \sum_{k=0}^{10} \frac{(-1)^k \pi^{2k+1}}{(2k+1)!} \thinspace r^{2k+1}
$$

Code: `engine/src/frames/resampling_kernel.h`, functions `half_turn_sine` and `resampling_lanczos3`.
Source: [S7] for the series. Starbench's choice: 11 terms, because the next one is below $2^{-60}$ of the
sum.

**Mitchell-Netravali** is the cubic filter of its authors with both of their constants at $1/3$:

$$
k(t) = \frac{1}{6}\begin{cases}
7\lvert t \rvert^3 - 12\lvert t \rvert^2 + \frac{16}{3} & \lvert t \rvert < 1 \cr
-\frac{7}{3}\lvert t \rvert^3 + 12\lvert t \rvert^2 - 20\lvert t \rvert + \frac{32}{3} & 1 \le \lvert t \rvert < 2 \cr
0 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/geometry.cpp`, function `kernel_weight`.
Source: [S4], equation 8.

**The cubic B-spline** has positive weights only:

$$
k(t) = \frac{1}{6}\begin{cases}
4 + \lvert t \rvert^2 (3\lvert t \rvert - 6) & \lvert t \rvert < 1 \cr
(2 - \lvert t \rvert)^3 & 1 \le \lvert t \rvert < 2 \cr
0 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/geometry.cpp`, function `kernel_weight`.
Source: [S4], equation 8 with the constants 1 and 0. Starbench's choice to offer it: it is very
smooth and free of rings, but softens stars and noise noticeably.

Bilinear, bicubic and Lanczos are 1 at 0 and exactly 0 at every other whole number. Where the kernel
is not widened, a source point on the centre of a pixel therefore takes that sample as it is. The
B-spline and Mitchell-Netravali do not have this property: they soften the image a little even
there.

Bicubic, Lanczos and Mitchell-Netravali fall below 0 in places. These negative lobes keep detail
sharp, and they are what digs dark rings around bright stars. The section on the ringing limit says
how the rings are held back.

## Which interpolation to take

- **Lanczos-3** keeps stars and fine detail sharpest and is the default for Star Alignment, Reproject
  to Sky Grid and the layer transforms.
- **Lanczos-4** is a little sharper still and slower.
- **Bicubic** is sharper than bilinear.
- **Mitchell-Netravali** balances sharpness and smoothness. It suits strong reductions, where it
  keeps the noise from turning into coarse grain.
- **Bilinear** is smooth and a little soft, and it never overshoots.
- **Cubic B-spline** is very smooth and free of rings, but softens stars and noise noticeably.
- **Nearest neighbour** makes no new values. Edges become jagged and stars shift by up to half a
  pixel. It is meant for tests and for images whose values must stay as they are.

Crop, Rotate and Resample also offer **Automatic**, which chooses by the reduction; the rule is on
the page [Geometric transforms](geometric-transforms.md).

## Widening where the image is reduced

If a result pixel covers more than one pixel of the source image, a kernel of its usual width would
skip samples, and noise and fine detail would turn into coarse patterns. The kernel is therefore
stretched to the area a result pixel covers, so that it averages over that area. With $D_x$, the row
of $D$ that belongs to the columns of the source image:

$$
f_x = \max(1, \lvert D_x \rvert), \qquad \lvert D_x \rvert = \sqrt{D_{xx}^2 + D_{xy}^2}
$$

Code: `engine/src/frames/resampling_kernel.h`, function `resampling_widening`;
`engine/src/processes/geometry.cpp`, functions `finish_plan` and `interpolate_samples`.
Source: [S5]; [S8] for the form of the root in `resampling_widening`.

Where frames are resampled onto a reference, the last place of $f$ matters. If the end of the kernel falls
exactly on a sample, one unit more gives that sample a weight of about $10^{-17}$ instead of none. The weight
changes nothing, but the sample then counts for the [clamp](#the-ringing-limit), and the pixel can change
visibly. Star Alignment on the CPU and on a GPU device and the first result of Drizzle Integration therefore
compute $f$ by the same operations in the same order.

$f_y$ follows in the same way from the other row. $D$ comes from the map:

- For a turn and a scale by the factor $z$ it gives $f = \max(1, 1/z)$. An enlargement does not
  widen the kernel.
- A layer transform scales the layer along its own axes before it turns it, so there
  $f_x = \max(1, 1/\lvert z_x \rvert)$ and $f_y = \max(1, 1/\lvert z_y \rvert)$ with the two scales
  $z_x$ and $z_y$.
- In Star Alignment, $D$ is the derivative of the matrix of the transformation, for a projective one
  at each pixel. A [distortion spline](distortion-spline.md) moves the source point but does not
  widen the kernel.
- In Reproject to Sky Grid, $D$ is measured once for each cell of 16 × 16 pixels. A cell with a corner
  that has no source point is not widened.

Nearest neighbour is never widened. It picks samples and aliases when an image is reduced.

## The weighted sum

Along each axis the kernel gives a weight to every sample within its reach, and the weights are
divided by their sum:

$$
a_i = \frac{k\left((i - x) / f\right)}{\sum_l k\left((l - x) / f\right)}, \qquad
\lvert i - x \rvert \le r f
$$

Code: `engine/src/sampling/interpolation.h`, function `axis_taps`;
`engine/src/processes/geometry.cpp`, function `kernel_taps`.
Source: [S3] for the normalised weights; [S5] for the kernel stretched by $f$.

A constant image stays constant because the sum of the weights is 1. The weights $b_j$ of the rows
follow in the same way. A sample beyond the edge, with $i < 0$ or $i > N - 1$, is replaced by the
nearest sample of the edge, so that values near the edge are not pulled towards 0. The value is then

$$
u = \sum_j b_j \sum_i a_i v_{ij}
$$

Code: `engine/src/sampling/interpolation.h`, functions `interpolate` and `interpolate_known`.
Source: [S5], through the separable kernel described in `engine/include/starbench/layer_transform.h`.

## Samples without a value

A sample can be NaN (no value) or infinite, for example where calibration found a dead pixel. There
are two rules.

**Holes stay as they are.** Star Alignment, Reproject to Sky Grid, Crop, Rotate, Resample, Gradient
Removal by Reference and the first result of Drizzle Integration count such a sample as unknown. If
the pixel that contains the source point has no finite value, the result is NaN. In Reproject to Sky
Grid it then gets the fill for pixels outside the image, whatever the interpolation. Elsewhere
nearest neighbour copies the sample as it is, an infinity too. If that pixel has a finite value, the
sum runs over the finite samples only and is divided by the sum $W$ of their weights:

$$
u = \begin{cases}
\dfrac{1}{W}\sum\limits_{v_{ij}\thinspace\text{finite}} a_i b_j v_{ij} & W \ge \frac{1}{4} \cr
\text{nearest sample} & W < \frac{1}{4}
\end{cases}
\qquad W = \sum\limits_{v_{ij}\thinspace\text{finite}} a_i b_j
$$

Code: `engine/src/sampling/interpolation.h`, function `interpolate_known`.
Source: [S6] for the quotient; the nearest sample below a quarter is Starbench's choice: weights of
both signs can nearly cancel, and the quotient would then have no meaning.

Where frames are resampled onto a reference, and in the first result of Drizzle Integration, the bound is
$\frac{1}{4} - 2^{-49}$ (`least_known_weight` in `engine/src/frames/resampling_kernel.h`). A source point on
the corner of a pixel with three quarters of the kernel missing leaves exactly a quarter, and there the
rounding must not decide.

A hole therefore covers the same part of the picture as before, to within a pixel, and no rings
start from it. In an image enlarged to twice its size, a hole of one pixel becomes one of four.

**Holes spread.** The layer transforms let such a sample act on every pixel whose kernel reaches it.
A NaN gives NaN. Infinities of one sign give that infinity, and infinities of both signs give NaN.

## The ringing limit

Next to a bright star the negative lobes push the value below the sky and leave a dark ring. The
first remedy is to hold the value within the range of the samples it was computed from:

$$
s_{lo} \le u \le s_{hi}
$$

Code: `engine/src/sampling/interpolation.h`, functions `interpolate` and `ringing_limited`;
`engine/src/processes/geometry.cpp`, function `interpolate_samples`.
Starbench's choice: no value goes beyond its samples, which stops the overshoot that [S4] describes.

This limit is called the clamp. It applies to bicubic, Mitchell-Netravali and Lanczos; the others
never overshoot. It is all the layer transforms, Crop, Rotate and Resample do.

The clamp alone still leaves a ring, because the kernel also reaches the dark sky beyond it.
Wherever frames are resampled onto a reference or a sky grid (Star Alignment, Channel alignment,
Preprocessing, Astronomy tools, Reproject to Sky Grid, the first result of Drizzle Integration), the
range is therefore narrowed. For $\rho < 1$ the value is held to

$$
n_{lo} - \rho (n_{lo} - s_{lo}) \le u \le n_{hi} + \rho (s_{hi} - n_{hi})
$$

Code: `engine/src/sampling/interpolation.h`, function `ringing_limited`.
Starbench's choice: $\rho$ goes without a step from the range of the nearest samples to the range of
all samples used.

Both limits hold before the light is given back. After that a pixel can lie a little beyond its own
limit ([Compensated clamp](compensated-clamp.md)).

$\rho$ is the parameter **Ringing limit** (`ringing_limit`). At 1 the clamp acts alone. At 0 the
limit is the range of the nearest samples. The default 0.3 keeps rings shallow. Drizzle
Integration's first result uses 0.3 always. The limit has no effect with bilinear and nearest
neighbour.

The nearest samples are those of a box around the source point, with $g$ samples on each side along
each axis:

$$
g = \begin{cases}
1 & f < 2 \cr
\lfloor f \rfloor & f \ge 2
\end{cases}
$$

Code: `engine/src/sampling/interpolation.h`, function `ringing_span`.
Starbench's choice: these are the most samples that always lie within the central lobe of the
widened kernel, which reaches $f$ samples each way.

Without a reduction these are the four samples around the point. In a strong reduction the value is
an average over many samples, and the four nearest could miss it: rows with the values 0, 1, 1, 0
reduced by four have the mean 0.5, but the four nearest alone would hold them to 0.7.

Limiting a value changes the light of the image. The page
[Compensated clamp](compensated-clamp.md) describes how that light is given back.

## Edge cases

- **Source point outside the image:** the kernel is not evaluated. Star Alignment writes NaN there;
  the other tools fill as their pages say.
- **No sample with a weight:** the nearest sample is taken.
- **Fewer samples than the kernel is wide:** the samples of the edge are repeated, so an image of one
  pixel gives its value at every point inside it.
- **Nearest samples:** the box is cut at the edges of the image, and samples without a value are
  left out. If none is left, the clamp acts alone.
- **Moves by whole pixels, quarter turns and mirror images** in Crop, Rotate and the layer
  transforms copy the samples and interpolate nothing, if pixel centres fall on pixel centres. Star
  Alignment copies a frame whose transformation is the identity.

## Accuracy

The value is computed in double precision and rounded once to a 32-bit float. A pixel that takes
part in giving light back is rounded a second time. The result does not depend on the number of
threads.

Star Alignment, also in Preprocessing, can resample frames with Lanczos-3 and bicubic on a GPU device, with
the bits of the CPU (`tests/resampling_gpu_test.cpp`);
[Star Alignment](../procedures/star_alignment.md#gpu) says when. Everywhere else interpolation runs on the
CPU.

`tests/star_alignment_test.cpp` checks Star Alignment on synthetic stars:

- Isolated stars of 3.2 pixels (full width at half maximum) keep their light within 1 % with
  Lanczos-3 and bicubic.
- With the ringing limit at 0.3, the light missing below the sky next to stars is less than 0.7 of
  that with the clamp alone.

`tests/registration_test.cpp` checks that a sample without a value makes exactly one result pixel
without a value. The accuracy of Crop, Rotate and Resample is on the page
[Geometric transforms](geometric-transforms.md).

## Sources

- [S1] R. G. Keys, "Cubic convolution interpolation for digital image processing", IEEE Transactions
  on Acoustics, Speech, and Signal Processing 29 (1981), 1153-1160. Used for: the bicubic kernel.
- [S2] C. E. Duchon, "Lanczos filtering in one and two dimensions", Journal of Applied Meteorology 18
  (1979), 1016-1022. Used for: the window of the Lanczos kernels.
- [S3] K. Turkowski, "Filters for common resampling tasks", in A. S. Glassner (ed.), Graphics Gems,
  Academic Press 1990, 147-165. Used for: the Lanczos kernel of three lobes and normalised weights.
- [S4] D. P. Mitchell and A. N. Netravali, "Reconstruction filters in computer graphics", Computer
  Graphics 22(4) (Proceedings of SIGGRAPH 88), 221-228. Used for: the Mitchell-Netravali
  kernel, the form of the cubic B-spline and the description of ringing.
- [S5] P. S. Heckbert, "Fundamentals of Texture Mapping and Image Warping", Master's thesis,
  University of California, Berkeley, 1989. Used for: computing each result pixel from its source
  point, and widening the kernel.
- [S6] H. Knutsson and C.-F. Westin, "Normalized and differential convolution", Proceedings of the
  IEEE Conference on Computer Vision and Pattern Recognition (1993), 515-523. Used for: the weighted
  mean over the known samples.
- [S7] M. Abramowitz and I. A. Stegun, "Handbook of Mathematical Functions", National Bureau of
  Standards (1964), 4.3.65. Used for: the series of the sine.
- [S8] C. F. Borges, "An Improved Algorithm for hypot(a,b)", arXiv:1904.09481 (2019). Used for: the
  corrected root of the sum of two squares, without a fused multiply-add.
