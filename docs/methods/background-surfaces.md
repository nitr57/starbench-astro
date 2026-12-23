<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Background surfaces

Used by: [Gradient Removal](../processes/gradient_removal.md),
[Gradient Removal by Reference](../processes/reference_gradient_removal.md),
[Halo Removal](../processes/halo_removal.md),
[Field Illumination](../procedures/field_illumination.md),
[Astronomy tools](../procedures/astronomy_tools.md) (Light Pollution Simulator)

A background surface is a smooth surface laid through the sky of an image, under its stars, galaxies
and nebulae. Light pollution, moonlight and dark corners are such surfaces, and subtracting one or
dividing by it makes the background even; the processes above share the ways to fit it.

The surface is fitted to the sky levels of a grid of cells, which
[Sky background](sky-background.md) describes. Each channel is fitted on its own.

## Symbols

| Symbol | Meaning |
|---|---|
| $W$, $H$ | width and height of the image in pixels |
| $x$, $y$ | a position in the image in pixels, from its left and top edge; the centre of the first pixel is at 0.5 |
| $g_i$ | sky level of cell $i$ |
| $S$ | the fitted surface; $S_i$ is its value at the centre of cell $i$ |
| $r_i$ | residual of cell $i$: $g_i - S_i$ |
| $w_i$ | weight of cell $i$ in the fit |
| $\varepsilon$ | smallest scatter that is told from 0 |
| $k$ | the parameter **Tolerance** (`tolerance`) |
| $u$, $v$ | position on a scale from $-1$ to 1 across the image |
| $d$ | degree of the polynomial, the parameter **Degree** (`degree`) |
| $P_n$ | Legendre polynomial of degree $n$ |
| $c_{mn}$ | coefficients of the polynomial |
| $N$ | number of cells along the longer side |
| $s$ | stiffness as a fraction of the longer side |
| $\lambda$ | weight of the smoothness |
| $Q$ | roughness of the surface |
| $\omega$ | angular frequency of a ripple, per cell |
| $\ell_i$ | local residual of cell $i$ |
| $p$ | reach of the window around a cell, in cells |
| $\tau$ | scatter of the local residuals |
| $L$ | background level that is kept |
| $C$ | correction: what is subtracted, or what the image is divided by |
| $I$, $J$ | sample of the image before and after the correction |

## Which surface when

| Surface | Follows | Take it for |
|---|---|---|
| Polynomial | a slope or a gentle bend over the whole image | simple gradients, and images full of nebulae as long as sky is left between them |
| Flexible surface | everything larger than its stiffness | a light dome on one side together with dark corners |
| Surface with a reference | what the reference does not show | a nebula that leaves hardly any sky in the frame |

The first two know only the image. They cannot tell a large nebula from a gradient of the same size.
A stiff surface keeps more of the nebula, a soft one follows the gradient better. If nebulae lose
their faint parts, lower the degree or raise the stiffness. Where a nebula covers more cells than
the sky, the polynomial takes the nebula for the background. Gradient Removal warns when the darkest
cells lie well below its polynomial, a sign of this.

## The polynomial

The image is spread over a scale from $-1$ to 1 in both directions:

$$
u = \frac{2x}{W} - 1, \qquad v = \frac{2y}{H} - 1
$$

Code: `engine/src/processes/gradient_removal.cpp`, function `scaled`.
Starbench's choice: with Legendre polynomials on this scale the least-squares problem stays well
conditioned.

The surface is a sum of products of Legendre polynomials:

$$
S(u, v) = \sum_{m + n \le d} c_{mn} P_m(u) P_n(v)
$$

Code: `engine/src/processes/gradient_removal.cpp`, functions `evaluate` and `coefficient_count`.
Starbench's choice: together these products give every polynomial of degree $d$, and they keep the
fit stable at higher degrees.

A surface of degree $d$ has $(d + 1)(d + 2) / 2$ coefficients: 3 for a plane, 6 for degree 2. The
Legendre polynomials start with $P_0(u) = 1$ and $P_1(u) = u$ and go on with

$$
P_{n+1}(u) = \frac{(2n + 1) \thinspace u \thinspace P_n(u) - n P_{n-1}(u)}{n + 1}
$$

Code: `engine/src/processes/gradient_removal.cpp`, function `legendre`.
Source: [S1].

The coefficients are those for which the squared distances from the levels are smallest, summed over
the cells in use. See [Least squares](least-squares.md).

$$
\sum_{i \text{ in use}} (g_i - S_i)^2 \rightarrow \min
$$

Code: `engine/src/processes/gradient_removal.cpp`, function `fit`.
Source: [S2].

### Leaving out cells on objects

Some cells lie on a nebula, a galaxy or the halo of a bright star. They are left out in rounds:

1. The first fit uses the cells whose level is near the median of all levels, by the rule below with
   the levels in place of the residuals. If a strong gradient leaves too few of them, it uses all.
2. After each fit, a cell is in use for the next one if its residual is near the median residual.
3. The rounds end when the cells in use no longer change, or after ten fits.

$$
\lvert r_i - \text{median}(r) \rvert \le k \cdot \max(1.4826 \cdot \text{MAD}(r), \varepsilon)
$$

Code: `engine/src/processes/gradient_removal.cpp`, function `fit_background`.
Source: [S3] for clipping around the median; applying it to the residuals of a surface is
Starbench's choice: it leaves out cells that are not sky, such as those on nebulae, galaxies and
halos larger than a cell.

Median and median absolute deviation (MAD) are those of the cells in use. All cells with a level are
judged, so a cell that was left out can come back. The floor $\varepsilon$ is $1.2 \cdot 10^{-7}$
times the largest absolute level, the precision of the samples. It keeps an image without noise from
losing cells at random.

At least twice as many cells as coefficients have to stay in use. If a round would leave fewer, the
last surface is kept.

## The flexible surface

A polynomial bends the same way everywhere. The flexible surface is a grid of values, one for each
of 64 cells along the longer side, held together like a thin metal plate: bending costs, and the fit
weighs how far the plate stays from the levels against how much it bends. The stiffness sets how
readily it bends.

$$
\sum_i w_i (g_i - S_i)^2 + \lambda Q(S) \rightarrow \min
$$

Code: `engine/src/processes/flexible_surface.cpp`, functions `smooth_surface` and `smooth_surfaces`.
Source: [S4].

$Q$ is the bending energy of a thin plate, $\int (S_{xx}^2 + 2 S_{xy}^2 + S_{yy}^2)$, where
$S_{xx}$, $S_{xy}$ and $S_{yy}$ are the second derivatives of the surface. It is 0 for a plane, so a
plain slope costs nothing. All lengths are measured in cells: the longer side of the image divided
by $N$ is 1.

### Stiffness

$$
\lambda = \left(\frac{s N}{2 \pi}\right)^4
$$

Code: `engine/src/processes/gradient_removal.cpp`, function `fit_flexible`.
Starbench's derivation: from the minimum above for a ripple of angular frequency $\omega$ with all
weights 1. Its bending energy is $\omega^4$ times its square, so the surface follows it with the
factor $1 / (1 + \lambda \omega^4)$. Setting this to 1/2 at the wavelength $sN$, where
$\omega = 2 \pi / (sN)$, gives $\lambda$.

The parameter **Stiffness** (`stiffness`) is $s$ in percent. So a dip or bump of the background as
long as the stiffness is followed with half its height, longer ones more closely, shorter ones
hardly. This holds away from the edges of the image, where the plate ends free, and where all
weights are 1. A very small $\lambda$ gives the levels themselves, a very large one a plane.

### Passing under objects

With equal weights the surface would run through nebulae. Cells that stand above their surroundings
therefore get a very small weight, and the surface is fitted again until the weights no longer
change, or after 20 fits.

What counts is not the residual but the local residual, the residual less the median of those
around it. An object stands out from its neighbours, while a gradient that a stiff surface cannot
quite follow leaves residuals that change slowly.

$$
\ell_i = r_i - \text{median of } r \text{ over } (2p + 1) \times (2p + 1) \text{ cells around } i,
\qquad p = \max\left(2, \text{round}\left(\frac{sN}{4}\right)\right)
$$

The scatter is read from the cells below their surroundings, because stars, galaxies and nebulae
only make cells brighter:

$$
\tau = \max\left(1.4826 \cdot \text{median}_{\ell_i < 0} \lvert \ell_i \rvert, \varepsilon\right)
$$

$$
w_i = \begin{cases}
0 & \text{cell without a level} \cr
0.001 & \ell_i > k \tau \text{ or } \ell_i < -2 k \tau \cr
0.001 & \ell_i > 0 \text{ and a neighbour has } \ell > k \tau \cr
1 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/gradient_removal.cpp`, function `fit_flexible`.
Source: [S5] for fitting again and again with small weights above the surface; the tolerance, the
local residual, the rule for neighbours and the rule for dark cells are Starbench's choice: with the
weights of the source the surface sinks to the lower edge of the noise.

The neighbours are the cells to the left, right, above and below. The third line takes in the faint
edge of a nebula. The second one also leaves out dark clouds and borders without data. The idea of
using this method on the sky of an image comes from [S6].

Field Illumination fits the same surface with the same weights and a fixed stiffness of 25 percent
(`smooth_background` in `engine/src/illumination/illumination.cpp`).

### From the cells to the pixels

A polynomial has a value at every pixel. The flexible surface has values only at the cell centres.
Between them runs a natural cubic spline, a smooth curve through all points: first along each row of
cells, then along each column of pixels. So no grid shows in the result, and a plane stays a plane.

| Symbol | Meaning |
|---|---|
| $t$ | position of a pixel centre along the row or column |
| $t_j$, $z_j$ | position and value of point $j$ of the row or column |
| $z''_j$ | second derivative of the spline at point $j$ |
| $h_j$ | distance $t_{j+1} - t_j$ |
| $\alpha$, $\beta$ | share of point $j$ and of point $j + 1$ at $t$ |

For $t$ between $t_j$ and $t_{j+1}$:

$$
z(t) = \alpha z_j + \beta z_{j+1}
+ \frac{h_j^2}{6} \left((\alpha^3 - \alpha) z''_j + (\beta^3 - \beta) z''_{j+1}\right),
\qquad \alpha = \frac{t_{j+1} - t}{h_j}, \quad \beta = \frac{t - t_j}{h_j}
$$

Code: `engine/src/processes/flexible_surface.cpp`, type `NaturalSpline`, function `piece`.
Source: [S7].

The second derivatives $z''_j$ follow from the condition that the slope has no jump at any centre;
at the two outermost centres they are 0:

$$
h_{j-1} z''_{j-1} + 2 (h_{j-1} + h_j) z''_j + h_j z''_{j+1}
= 6 \left(\frac{z_{j+1} - z_j}{h_j} - \frac{z_j - z_{j-1}}{h_{j-1}}\right)
$$

Code: `engine/src/processes/flexible_surface.cpp`, type `NaturalSpline`, function
`second_derivatives`; the pixels of an image: type `PixelSurface`.
Source: [S7].

Between the outermost centres and the edge of the image the surface goes on as a straight line.

### The bending energy on the grid

This section is for those who build the method anew. On the grid of cells the energy is a sum:

$$
Q(S) = \sum a_x a_y (D_{xx} S)^2 + \sum 2 h_x h_y (D_{xy} S)^2 + \sum a_x a_y (D_{yy} S)^2
$$

Code: `engine/src/processes/flexible_surface.cpp`, function `smooth_surfaces`.
Source: [S4] for the smoother in two dimensions; the divided differences for uneven spacing are
Starbench's choice: cells are not all of the same size, and this way a plane costs exactly nothing.

| Symbol | Meaning |
|---|---|
| $D_{xx} S$, $D_{yy} S$ | second derivative of the parabola through three neighbouring cells of a row, and of a column |
| $D_{xy} S$ | over a block of two by two cells: the sum of the two values on one diagonal less the sum of those on the other, divided by $h_x h_y$ |
| $h_x$, $h_y$ | distances between the centres of neighbouring cells along each side |
| $a_x$, $a_y$ | length a cell stands for along each side: half the distance between its two neighbours, at the edge the distance to its one neighbour, and 1 in a grid of a single row or column |

With the values $S_{-}$, $S_0$, $S_{+}$ of three neighbouring cells and the distances $h_{-}$ and
$h_{+}$ between them, the second derivative is
$2 S_{-} / (h_{-}(h_{-} + h_{+})) - 2 S_0 / (h_{-} h_{+}) + 2 S_{+} / (h_{+}(h_{-} + h_{+}))$.

## Subtracting or dividing

A gradient that adds light, such as light pollution, is subtracted. Dimming, such as vignetting, is
divided out. To keep the brightness of the image, the level $L$ stays: the median of the levels of
the cells in use, for the flexible surface those with weight 1.

$$
C = S - L, \quad J = I - C \qquad \text{or} \qquad C = \frac{S}{L}, \quad J = \frac{I}{C}
$$

Code: `engine/src/processes/gradient_removal.cpp`, function `correct_pixel`.
Starbench's choice: written this way, $C$ is a layer of its own that the blend mode Subtract or
Divide turns into the same result.

The parameter **Correction** (`correction`) selects the form. Without **Keep background level**
(`keep_level`), which only subtraction allows, $L$ is 0 and the background ends up near 0. See
[Blend modes](blend-modes.md).

## A surface with a reference

Gradient Removal by Reference knows what the sky should look like from a second image of the same
field. The cells of the image are described as the cells of the reference times a scale, plus a
flexible surface. Nebulae that both images show go into the first part, and only what the reference
does not show stays in the surface.

| Symbol | Meaning |
|---|---|
| $T_i$, $R_i$ | mean of cell $i$ in the image and in the reference, without the pixels near stars |
| $B$ | scale of the reference: how bright its sky appears in the image |
| $K$ | the smoother: $K T$ is the flexible surface through the values $T_i$ with the present weights |
| $K_{ii}$ | share of the value of cell $i$ itself in its smoothed value |
| $\sigma_i$ | noise of $R_i$ |

For a given scale the surface is the one that minimises

$$
\sum_i w_i (T_i - B R_i - S_i)^2 + \lambda Q(S)
$$

which gives $S = K T - B \thinspace K R$. The scale is found from what the smoother leaves of both
images, the structures smaller than the stiffness:

$$
B = \frac{\sum_i w_i R_i (T_i - (K T)_i)}
{\sum_i w_i \left(R_i (R_i - (K R)_i) - \sigma_i^2 (1 - K_{ii})\right)}
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, function `fit_channel`.
Source: [S8] for fitting a scale together with a smooth background, [S4] for the smoother and [S10]
for the term with $\sigma_i^2$.

Without the last term $B$ would minimise the sum above as well. But the noise of the reference
multiplied by itself adds to the denominator and would pull $B$ towards 0; the term takes this off.
$K_{ii}$ is estimated by smoothing 16 fields of random signs [S11] and held between 0 and 1.

The noise $\sigma_i$ is that of one pixel of the reference divided by the square root of the number
of its pixels that the cell averages. The noise of a pixel is measured along the rows, away from
stars: 1.4826 times the MAD of the differences between a pixel and the mean of its left and right
neighbours, divided by $\sqrt{3/2}$ (function `reference_pixel_noise` in the same file).

$B$ does not always come from this fit:

- With **Reference scale** (`reference_scale`) set to **Given**, it is the number in **Given
  scales** (`given_scales`).
- If the fitted scale is not above 0 or uncertain by more than 20 percent, and this matters for the
  result, the ratio of the flux factors in the headers of both images takes its place. Without these
  factors, and always with the vignetting part, the process stops with a message instead.
- With the **Vignetting part** (`vignetting`), $B$ varies over the image, and the fit finds four
  numbers at once. [The page of the process](../processes/reference_gradient_removal.md) describes
  this.

The stiffness is the parameter **Gradient scale** (`gradient_scale`) in percent, with $\lambda$ as
above (function `cell_layout` in the same file). $N$ lies between 16 and 64.

The weights are the same above and below the surface: 1 where the residual $T_i - B R_i - S_i$ lies
within $k$ robust widths of its median, otherwise 0.001. The fit is repeated until they no longer
change, or after 20 fits. If fewer than 8 cells would keep the weight 1, or 12 with the vignetting
part, the last fit stays. The least width is 0.002 times the spread of the $T_i$ from their 10th to
their 90th percentile, and not below $1.2 \cdot 10^{-7}$ times the largest $\lvert T_i \rvert$.

$L$ is the median of $S$ over the cells of weight 1. The correction $C = S - L$ is stored at a small
grid of points, at least 6 and at most 25 along the longer side, and brought to the pixels by the
splines above.

## A plane beyond a halo

Halo Removal needs the sky only just outside one halo, and takes a plane for it. The plane is fitted
to the pixels between the reach of the halo and 1.25 times that reach. Other stars, clipped pixels,
the spikes of the star and pixels without a value are left out.

Closer than 512 pixels to the centre every pixel is taken. Farther out only a part is: the distance
is divided by 256 pixels and rounded down, and one pixel in the square of this number is taken. That
is one in 4 from 512 pixels on and one in 9 from 768 on. A hash of the position chooses them and not
a grid, so that a periodic pattern of the image is never taken or left as a whole (`sampled` in
`engine/src/processes/halo_removal.cpp`; the hash is from [S12]).

| Symbol | Meaning |
|---|---|
| $\xi_j$, $\eta_j$ | distance of pixel $j$ from the centre of the halo, across and down, in units of the reach |
| $\kappa_0$, $\kappa_1$, $\kappa_2$ | coefficients of the plane |
| $\rho_j$ | residual of pixel $j$: its sample less the plane |
| $q_j$ | residual in units of the distance at which a pixel loses all its weight |
| $\theta_j$ | weight of pixel $j$ |

$$
S = \kappa_0 + \kappa_1 \xi_j + \kappa_2 \eta_j
$$

$$
\theta_j = \begin{cases}
(1 - q_j^2)^2 & \lvert q_j \rvert < 1 \cr
0 & \text{otherwise}
\end{cases},
\qquad q_j = \frac{\rho_j}{4.685 \cdot 1.4826 \cdot \text{MAD}(\rho)}
$$

Code: `engine/src/processes/halo_removal.cpp`, function `fit_background`.
Source: [S9] for the weights. The plane, the ring and its width are Starbench's choice: the code
gives no reason for them.

All weights start at 1. The weighted least-squares fit and the weights take turns, at most ten
times. A pixel far from the plane, such as one on an overlooked star, thus loses its say step by
step. With fewer than 30 pixels the median takes the place of the plane.

## Other surfaces

- Gradient Removal by Reference can first take the reference's own gradient away (**Reference
  gradient**, `reference_gradient`): Gradient Removal with a polynomial of degree 1 or 2, on the
  whole field of the reference.
- The Light Pollution Simulator runs Gradient Removal with a polynomial of degree 2 on a reduced
  copy of the image.
- [Line Pattern Removal](../processes/line_pattern_removal.md) interpolates between the levels of
  the cells without a fit.
- The surface that brings the frames of a night to one level is described in [Normalisation
  model](normalisation-model.md), the levels of the tiles of a mosaic on the page of [Match
  Fields](../processes/field_match.md).

## Edge cases

- Cells without a level take no part in the fit; the surface runs on underneath them.
- Gradient Removal leaves a channel without any finite sample as it is. Its polynomial needs twice
  as many cells with a level as it has coefficients, 12 for degree 2; its flexible surface needs
  three cells that do not lie on one line. With fewer, it stops with a message. If every cell of the
  flexible surface was taken for an object, $L$ is the median of all cells with a level.
- Gradient Removal by Reference needs at least 8 cells with a value in both images, 12 when it fits
  the vignetting part, and they must not lie on one line. With fewer, also for a channel without any
  finite sample, it stops with a message. It also stops if no cell keeps the weight 1.
- Field Illumination does not stop: where fewer than three cells have a level, or all of them lie on
  one line, it has no smooth background to show.
- Halo Removal needs at least 3 pixels of sky in the ring. With fewer, it subtracts nothing for this
  star and says so.
- Dividing needs $L$ and the whole surface above 0. Otherwise Gradient Removal stops with a message.
- NaN stays NaN and infinite samples stay infinite when a surface is subtracted. Nothing is clipped,
  so samples darker than the background can fall below 0.

## Accuracy

The surfaces are fitted on the CPU in double precision and give the same result with any number of
threads. None of the processes above has a GPU kernel for them. The correction $C$ is rounded once
to a 32-bit float.

- `tests/gradient_removal_test.cpp` removes a plane from an image without noise. The polynomial
  leaves it even within 1e-6 at a level of 0.2.
- The same file lays the correction as a layer above the image: the result is bit-equal to that of
  the process, for both surfaces, subtracted and divided.

How well a surface follows a real sky depends on the image.
`tests/gradient_removal_flexible_test.cpp` measures it on a made sky with a light dome, dark
corners, stars and a faint nebula. There the flexible surface with a stiffness of 20 percent differs
from the true background by less than 0.12 noise widths and keeps more than 85 percent of the
nebula. A polynomial of degree 2 differs by more than 1 noise width. The two noise figures are root
mean squares over the sky, a constant offset left out.

## Sources

- [S1] M. Abramowitz and I. A. Stegun, "Handbook of Mathematical Functions", National Bureau of
  Standards Applied Mathematics Series, U.S. Government Printing Office, 1964, formula 22.7.10.
  Used for: the recurrence of the Legendre polynomials.
- [S2] G. H. Golub and C. F. Van Loan, "Matrix Computations", 4th ed., 2013, chapter 5. Used for:
  the least-squares fit of the polynomial.
- [S3] E. Bertin and S. Arnouts, "SExtractor: Software for source extraction", Astronomy and
  Astrophysics Supplement Series 117 (1996), 393-404, section on background estimation. Used for:
  the iterative clipping.
- [S4] P. H. C. Eilers, "A perfect smoother", Analytical Chemistry 75 (2003), 3631-3636. Used for:
  the flexible surface.
- [S5] P. H. C. Eilers and H. F. M. Boelens, "Baseline correction with asymmetric least squares
  smoothing", report, Leiden University Medical Centre, 2005. Used for: the weights of the flexible
  surface.
- [S6] Riccardo Paterniti, VeraLux Nox 1.0.1 (GPL-3.0-or-later),
  <https://gitlab.com/free-astro/siril-scripts>. Used for: the idea of applying [S5] to the sky
  background. No code was taken.
- [S7] W. H. Press, S. A. Teukolsky, W. T. Vetterling and B. P. Flannery, "Numerical Recipes", 3rd
  ed., 2007, section 3.3. Used for: the natural cubic spline. Only the method was taken, none of its
  code.
- [S8] C. Alard and R. H. Lupton, "A method for optimal image subtraction", ApJ 503 (1998), 325.
  Used for: the joint fit of a scale and a smooth background.
- [S9] F. Mosteller and J. W. Tukey, "Data Analysis and Regression", Addison-Wesley, 1977. Used
  for: the biweight in the plane beyond a halo.
- [S10] W. A. Fuller, "Measurement Error Models", Wiley, 1987, section 1.1. Used for: the term that
  takes the noise of the reference off the scale.
- [S11] M. F. Hutchinson, "A stochastic estimator of the trace of the influence matrix for
  Laplacian smoothing splines", Communications in Statistics - Simulation and Computation 19
  (1990), 433-450, and C. Bekas, E. Kokiopoulou and Y. Saad, "An estimator for the diagonal of a
  matrix", Applied Numerical Mathematics 57 (2007), 1214-1229. Used for: estimating $K_{ii}$ from
  random signs.
- [S12] G. L. Steele, D. Lea and C. H. Flood, "Fast splittable pseudorandom number generators", ACM
  SIGPLAN Notices 49(10) (Proceedings of OOPSLA 2014), 453-472, the finaliser of SplitMix64. Used
  for: the choice of the sampled pixels in the plane beyond a halo.
