<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Normalisation model

Used by: [Integration](../procedures/integration.md),
[Drizzle Integration](../procedures/drizzle_integration.md),
[Local Normalisation](../procedures/local_normalisation.md), [Masters](../procedures/masters.md),
[Preprocessing](../procedures/preprocess.md), [Pixel rejection](pixel-rejection.md) and
[Frame weights](frame-weights.md)

The frames of one target differ in the brightness of the sky and in how much light the air let
through. Normalisation brings them to the level of one reference frame, with one set of numbers for
a whole frame or with a map that changes from pixel to pixel. It is shared because samples can only
be compared, rejected and averaged after it.

## Symbols

| Symbol | Meaning |
|---|---|
| $v$ | A sample as it stands in the frame |
| $v'$ | The same sample after the normalisation |
| $i$ | Number of a frame; $i = 0$ stands for the reference frame |
| $m_i$, $s_i$ | Median and scale (spread) of frame $i$ in one channel |
| $o_i$, $k_i$, $r_i$ | Offset, factor and reference level of frame $i$ |
| $x$, $y$ | Position in pixels from the top left corner; the centre of the first pixel is at 0.5, 0.5 |
| $W$, $H$ | Width and height of the frame in pixels |
| $k(x, y)$ | Brightness scale of a local normalisation: the factor at a position |
| $k_c$, $g_x$, $g_y$ | Its value at the middle of the frame, and its change per pixel along $x$ and $y$ |
| $C$ | A constant taken off before the factor |
| $B(x, y)$ | Local offset at a position |
| $S$ | Normalisation scale in pixels, the parameter `scale` of Local Normalisation |
| $q$ | Nodes per normalisation scale, `samples_per_scale` |
| $d$ | Distance of the nodes in pixels |
| $v_T$, $v_R$ | Samples of the frame and of the reference at the same pixel |
| $b_T$, $b_R$ | Smooth backgrounds of the frame and of the reference |
| $\sigma_T$, $\sigma_R$ | Noise of one pixel of the frame and of the reference |
| $F_T$, $F_R$ | Light of the same star in the frame and in the reference |
| $a$ | Ratio $F_R/F_T$ of one star |
| $n$ | Number of values that are still kept in a rejection |
| $Q$ | Aperture correction of the brightness scale |

MAD is the median absolute deviation, see
[Robust statistics](robust-statistics.md#median-absolute-deviation). The numbers are measured and
applied for each channel on its own.

## Which normalisation to take

`normalisation` applies to the samples that are combined, `rejection_normalisation` to those the
[rejection](pixel-rejection.md) judges. Both start at `additive_with_scaling`.

| Value | Take it for |
|---|---|
| `additive_with_scaling` | Lights whose sky and transparency change over the night |
| `additive` | Frames that differ only by a constant, or whose scale cannot be measured |
| `multiplicative` | Flats, and other frames that differ by the strength of one light |
| `multiplicative_with_scaling` | Frames that differ by a factor, where the spread should match too |
| `local` | Lights with gradients that differ from frame to frame |
| `none` | Frames that are at one level already |

The first four and `none` are described in the next section, `local` in
[The local map](#the-local-map).

## One set of numbers per frame

$$
v' = (v - o_i) k_i + r_i
$$

Code: `engine/src/frames/integration.cpp`, function `integrate_frames`;
`engine/src/frames/frame_combination.cpp`, function `combine_frames`.
Source: [S1], chapter 4; [S2].

The numbers follow from the median and the scale of the frame and of the reference frame:

| Normalisation | $o_i$ | $k_i$ | $r_i$ |
|---|---|---|---|
| `none` | 0 | 1 | 0 |
| `additive` | $m_i$ | 1 | $m_0$ |
| `multiplicative` | 0 | $m_0/m_i$ | 0 |
| `additive_with_scaling` | $m_i$ | $s_0/s_i$ | $m_0$ |
| `multiplicative_with_scaling` | 0 | $(s_0/s_i)(m_0/m_i)$ | 0 |

Code: `engine/src/frames/integration.cpp`, function `set_normalisation`.
Source: [S1], chapter 4, and [S2] for the first four; [S3], equation 39, for multiplicative with
scaling; [S3] for a normalisation of its own for the rejection.

The reference frame keeps its samples in every one of them.

## Median and scale of a frame

Integration measures each channel on evenly spaced rows with together at most $2^{21}$ samples; a
smaller frame is measured whole. Samples that are not finite or that the
[range rejection](pixel-rejection.md#range-rejection) leaves out do not count. $m_i$ is the median
of the others.

Drizzle Integration reads the frames before they are registered. Of the same rows it takes only the
samples that show sky seen by every frame, unless a frame has fewer than 1000 such places in a
channel, whatever their samples hold; then all samples of the rows count, for every frame. A colour
mosaic is measured for each colour, on rows taken in pairs.

The scale should tell how strongly the light of the target comes through. A gradient of the sky is
no such light, but it widens the spread of the samples. So a smooth background is taken off first:

1. A grid of cells covers the frame: 8 along the longer side, or fewer, so that each is at least 64
   pixels long there. The shorter side is divided in proportion.
2. The background starts at 0. In each of three rounds, the median of what is left in each cell is
   added to it. A cell with fewer than 32 samples takes the
   [value of its neighbours](#the-background-of-a-frame).
3. Between the centres of the cells the background follows the
   [bicubic kernel](interpolation.md#the-kernels). Beyond the outer centres it goes on as the
   parabola through the last three cells. An even slope and an even bend of the sky are thus carried
   from the cells to the pixels without error.

Code: `engine/src/frames/integration.cpp`, functions `statistics_rows`, `frame_spread`, `cubic_taps`
and `extended_cells`; `engine/src/frames/drizzle.cpp`, function `measure_common_sky`.
Source: [S4] for the cubic convolution; the cells, the rounds and taking the background off are
Starbench's choice: a gradient carries no signal and must not count as spread.

The scale $s_i$ is the spread of what remains, about its median. `scale_estimator` chooses how it is
measured:

| Value | Scale | |
|---|---|---|
| `biweight_midvariance` | [biweight midvariance](robust-statistics.md#biweight-midvariance), its root over 1.009179 | Default of Integration. Leaves out what is far away and uses the rest well |
| `mad` | [1.4826 MAD](robust-statistics.md#median-absolute-deviation) | Default of Drizzle Integration. Least disturbed by outliers |
| `average_absolute_deviation` | [average deviation](robust-statistics.md#average-deviation) times $\sqrt{\pi/2}$ | Stars and trails count fully; for frames without outliers |

Code: `engine/src/frames/integration_pixel.cpp`, function `scale_of`.
Source: [S5], [S6], [S7] and [S17], through [Robust statistics](robust-statistics.md), which also
names the source of the factor of the average deviation.

All three estimate the standard deviation of normally distributed samples.

## Masters

Masters offer the first four rows of the [table](#one-set-of-numbers-per-frame) under the same
names. In Preprocessing flats always take `multiplicative`, bias and dark frames `none`. Three
things differ from Integration:

- The reference is the first frame of the list.
- $s_i$ is always 1.4826 MAD of the samples as they are. No background is taken off.
- A master to subtract is taken off every sample before the median and the scale are measured.

With `multiplicative` and `cfa_sites` on, each of the four places of the $2 \times 2$ cell of a
Bayer pattern has a median and a factor of its own. A change in the colour of the light then does
not look like an outlier.

Code: `engine/src/frames/frame_combination.cpp`, functions `measure_frames` and `set_normalisation`.
Source: [S1], chapter 4; [S6] and [S17] for the scale.

## The local map

One set of numbers cannot follow a gradient that moves through the night. The local map has a factor
and an offset for each pixel:

$$
v' = k(x, y) \thinspace (v - C) + B(x, y)
$$

Code: `engine/src/frames/local_normalisation.cpp`, functions `normalise` and
`apply_local_normalisation`.
Source: [S8] for the form of the map; [S9] for scale and sky that change across a frame.

$C$ is 0 in the data that Starbench makes; data files can hold another value. The factor is a plane:

$$
k(x, y) = k_c + g_x \left(x - \frac{W}{2}\right) + g_y \left(y - \frac{H}{2}\right)
$$

Code: `engine/src/frames/local_normalisation.cpp`, function `brightness_at`.
Source: [S9] for a scale that changes across the frame; the plane is Starbench's choice: it follows
a gradient of the transparency.

The two parts are measured from different things. The factor comes from
[the stars](#the-brightness-scale-from-the-stars), whose light has to pass the same air. The offset
comes from the backgrounds and takes up what the factor leaves:

$$
B(x, y) = b_R(x, y) - k(x, y) \thinspace b_T(x, y) \quad \text{at the nodes}
$$

Code: `engine/src/frames/normalisation_model.cpp`, function `offset_nodes`.
Starbench's derivation: the offset for which the normalised background of the frame, $k b_T + B$, is
that of the reference.

Between the nodes $B$ is a [smooth surface](#the-surface-between-the-nodes).

In Integration `normalisation` and `rejection_normalisation` take the map with the value `local`. If
data are given and neither has that value, the switches `local_output` and `local_rejection` decide,
and both are on. If the samples combined take the map, the [weights](frame-weights.md) use $k_c$ as
the factor of the frame. How the reference is made and where the data are kept is described in
[Local Normalisation](../procedures/local_normalisation.md).

## The background of a frame

The offsets are to follow the sky, not the nebula. The normalisation scale $S$ draws the line:
structures larger than $S$ are matched to the reference, smaller ones stay in the frame.

`scale` is taken to the nearest of the powers of two and three times the powers of two from 32 to
8192 pixels; of two equally near, the smaller. The offsets are found at nodes that lie $d$ pixels
apart:

$$
d = \frac{S}{q}
$$

Code: `engine/src/frames/local_normalisation.cpp`, function `model_grids`;
`engine/src/frames/normalisation_model.cpp`, functions `snap_normalisation_scale` and
`with_spacing`.
Source: [S8] for a coarse grid of offsets; its distance and the sizes offered are Starbench's
choice: the code gives no reason.

That is 128 pixels at the defaults of 1024 and 8. The frame is divided into equal cells no wider
than $d$, and each node is the centre of a cell. The background of a frame and of the reference is
built in these steps:

1. **Usable samples.** Only samples above `lowest_usable` (0.000045) and below `highest_usable`
   (0.85) take part. This leaves out empty borders and saturated stars.
2. **Fine cells.** Cells of `fill_spacing` (32) pixels, or of $d$ if that is smaller, take the
   median of their usable samples. A cell with fewer than half of its samples usable stays empty.
3. **Filling.** An empty cell takes the mean of its neighbours, up to eight, that have a value. This
   repeats until no cell is empty.
4. **Nodes.** Each node takes the median of the fine cells whose centres lie in its cell.
5. **Removing small structures.** A plane is fitted to the nodes and taken off. Median filters over
   squares of 3, 5, 9 … nodes then remove one size of structure after the other, and the plane is
   added again. At $q = 8$ there are three filters. The widest square always spans at most $q + 1$
   nodes, the length of one normalisation scale.

Code: `engine/src/frames/normalisation_model.cpp`, functions `cell_medians`, `fill_cells`,
`gather_nodes`, `robust_plane`, `median_layers` and `multiscale_median_background`;
`engine/src/frames/local_normalisation.cpp`, function `model_plane`.
Source: [S10] and [S11] for the median filters of growing size; [S12] for robust statistics in
cells; the filling and the plane are Starbench's choice: without the plane, the noise of the nodes
at the edge would be doubled into a slope.

The plane is a [least-squares fit](least-squares.md), done up to five times. Each time after the
first it leaves out nodes further from it than 3 times 1.4826 times the median distance. Beyond the
edge of the grid the filters continue the values mirrored through the outermost node.

### What the frame alone shows

A satellite trail or a passing cloud belongs to the frame and not to the sky. With
`outlier_rejection` on, a sample is left out of the background of the frame if it stands high there
and the reference does not show it:

$$
v_T - b_T > \tau_T \sigma_T \quad \text{and} \quad v_R - b_R < \tau_R \sigma_R
$$

Code: `engine/src/frames/normalisation_model.cpp`, function `outlier_mask`.
Starbench's choice: such structures must not bend the offsets of the frame.

$\tau_T$ is `frame_threshold` (3.2) and $\tau_R$ is `reference_threshold` (3.0). Where the reference
has no value, the first condition decides alone. $\sigma_T$ and $\sigma_R$ are measured from the
[multiresolution support](noise-estimation.md#from-the-multiresolution-support) of a band of rows
through the middle. $b_T$ and $b_R$ are taken at the fine cell of the pixel.

A single hot pixel is no trail. The first condition must therefore also hold for the median of the
usable samples in a square around the pixel, which reaches `hot_pixel_radius` (2) pixels to each
side; 0 switches this off. If any sample is left out, steps 1 to 5 are repeated once without those
samples. The reference itself is not tested.

### The surface between the nodes

The offsets at the nodes are joined by a cubic B-spline surface, along the rows and then along the
columns. It passes through every node, has no kinks, and carries a gradient on as a gradient out to
the edge of the frame. In one direction, with $u = x/d_x - 1/2$, $d_x$ the width of a cell,
$j = \lfloor u \rfloor$ and $t = u - j$, the value at $x$ is

$$
B(x) = \frac{(1 - t)^3}{6} c_{j - 1} + \frac{3t^3 - 6t^2 + 4}{6} c_j
+ \frac{-3t^3 + 3t^2 + 3t + 1}{6} c_{j + 1} + \frac{t^3}{6} c_{j + 2}
$$

Code: `engine/src/frames/normalisation_model.cpp`, functions `natural_spline_coefficients`,
`cubic_weights` and `taps`.
Source: [S13] for the interpolating spline; the ends are Starbench's choice: a linear sequence is
reproduced everywhere.

The coefficients $c_j$ follow from the offsets $B_j$ at the nodes 0 to $J$, by
$c_{j - 1} + 4 c_j + c_{j + 1} = 6 B_j$ between the ends and $c_0 = B_0$, $c_J = B_J$ at them, where
the surface has no curvature. Beyond the ends they are mirrored: $c_{-1} = 2c_0 - c_1$.

## The brightness scale from the stars

The same star has the same light in every frame. What changes is how much of it arrives, so the
ratio is a measurement of $k$ where the star stands:

$$
a = \frac{F_R}{F_T}
$$

Code: `engine/src/frames/local_normalisation.cpp`, function `brightness_scale`.
Source: [S8] for a scale from the photometry of stars.

A star counts if it is usable in both images, not saturated, and at least `faintest_star_snr` (40)
times as bright as its own error in both. The positions are those of the up to `most_stars` (24576)
brightest stars of the reference. The light is measured in a circle as described in
[Aperture photometry](aperture-photometry.md), with a radius of

$$
R = \frac{G}{2} \sqrt{\frac{\ln 10}{\ln 2}} \thinspace \mathrm{FWHM}
$$

Code: `engine/src/frames/local_normalisation.cpp`, function `photometry_options`.
Source: [S16] for the region at a tenth of the peak, its growth factor, the most stars and a
saturation level relative to the highest sample; the factor is Starbench's derivation: the distance
at which a Gaussian star has fallen to a tenth of its peak.

$G$ is `growth` (1), which gives 0.911 FWHM. FWHM is the median width of the stars of each image, so
the circle grows with the seeing. The ring for the sky begins 3 FWHM from the star, or 1 FWHM beyond
the circle if that is more, and is 2 FWHM wide. A star counts as saturated if a sample in its circle
reaches `saturation` (0.75) times the highest sample of the image, or if its top is flat.

With `match_brightness` off, $k$ is 1 and only the offsets are matched.

### Leaving out odd ratios

Variable stars, close pairs and failed measurements give odd ratios. Robust Chauvenet rejection asks
of each value how many values that far out are to be expected among $n$ normally distributed ones,
and drops it if that number is too small:

$$
n \thinspace \mathrm{erfc}\left(\frac{\lvert a - z \rvert}{\sqrt{2} \thinspace w}\right) < \lambda
$$

Code: `engine/src/frames/normalisation_model.cpp`, function `robust_chauvenet_mean`.
Source: [S14]; the default of $\lambda$ is Starbench's choice: the code gives no reason. Chauvenet's
criterion has 0.5, and a smaller $\lambda$ drops fewer values.

$\lambda$ is `rejection_limit` (0.3), and $\mathrm{erfc}$ is the complementary error function. The
rejection runs twice:

1. With the median as the centre $z$ and the [68.27 % value](robust-statistics.md#the-6827--value)
   as the width $w$. Many odd values hardly move these. Starbench's choice, simpler than [S14]: the
   value is the deviation of that rank as it is, where the paper takes the rank $0.683 n + 0.317$ and
   a correction factor for few values, and the more robust run that the paper recommends before this
   one is left out. The code gives no reason.
2. With the mean and the standard deviation, which are more exact once the worst values are gone.

In each run the value furthest out is tested and dropped, and $z$ and $w$ are measured again, until
the furthest one passes, $w$ is 0 or fewer than 3 values are left. With more than 20000 values, all
that fail are dropped at once. The scale is the mean of the values that remain, with
$g_x = g_y = 0$, unless the next section finds a slope.

### A slope across the frame

If one side of the frame lay behind thin cloud, the ratios change across it. So a plane is fitted to
all ratios by [least squares](least-squares.md), with the same rejection applied to their distances
from the plane. The plane replaces the mean only if the stars carry it. All of these must hold:

- At least `least_stars` ratios remain, and at least 10.
- The stars are spread over the frame: the standard deviation of their positions is at least 0.15 of
  the width and of the height. Spread evenly, it is 0.29.
- The stars fix the plane at the corners. For each corner $p$, with $\bar{p}$ the mean and $P$ the
  covariance of the $n$ star positions (divided by $n$), all in shares of width and height,

$$
(p - \bar{p})^T P^{-1} (p - \bar{p}) \le 2 \left(\frac{0.5}{0.15}\right)^2 = 22.2
$$

Code: `engine/src/frames/normalisation_model.cpp`, functions `robust_chauvenet_plane` and
`scale_plane_applies`.
Starbench's derivation: the value on the right belongs to stars centred on the frame with a standard
deviation of 0.15 of it each way.

- The slope is no accident. With $g = (g_x, g_y)$, $D$ the covariance of its errors and
  $\mu = n - 3$,

$$
g^T D^{-1} g \ge \mu \left(0.001^{-2/\mu} - 1\right)
$$

Code: `engine/src/frames/normalisation_model.cpp`, functions `robust_chauvenet_plane` and
`plane_significance_limit`.
Starbench's derivation: twice the value that Fisher's F with 2 and $\mu$ degrees of freedom exceeds
with a probability of 0.001. For many stars it is 13.8.

- The change across the frame, $(\lvert g_x \rvert W + \lvert g_y \rvert H)/k_c$, is at least 0.001.
- $k$ lies between 0.05 and 20 at every corner.

$D$ is a variance times the part of $(X^T X)^{-1}$ that belongs to the slopes, with a row
$(1, x, y)$ of $X$ for each ratio kept. The variance is the larger of two: that of the distances of
the ratios kept from the plane, with $n - 3$ in the denominator, and the square of the 68.27 % value
of the distances of all ratios from the plane, about their median. The rejection then cannot make a
slope look more certain than it is. If the variance is 0, any slope other than 0 counts as no
accident.

If the plane does not apply, the mean must be left with at least `least_stars` (10) ratios and lie
between 0.05 and 20.

### The light outside the circle

The circle holds most of a star's light but not all of it, and the share differs a little between
two frames of different seeing. It is measured on bright single stars in a circle that holds nearly
all of the light. $N$ is the light of a star in the normal circle and $A$ that in the wide one, of
2.5 FWHM or 0.5 FWHM more than the normal circle if that is wider:

$$
Q = \frac{\sum A_R / \sum N_R}{\sum A_T / \sum N_T}
$$

Code: `engine/src/frames/local_normalisation.cpp`, functions `aperture_correction` and
`wide_options`.
Source: [S15] for the correction of a small aperture by a larger one on bright stars; forming it
from the sums over the same stars in both images is Starbench's choice: the brightest stars,
measured best, count most.

The ring for the sky begins 1 FWHM beyond the wide circle and is 2 FWHM wide. A star enters if

- it is usable and brighter than 0 in all four measurements,
- it reaches 40 times its error in the wide circle of the reference,
- no other star found in the reference lies closer than the outer edge of the wider of the two
  rings,
- its own ratio lies within 4 times 1.4826 MAD of the median ratio.

$k_c$, $g_x$ and $g_y$ are multiplied by $Q$ only where it differs from 1 by more than 3 of its
standard errors, so that the noise of the wide circle stays out of a frame of the same seeing:

$$
\lvert Q - 1 \rvert > 3 \varepsilon Q, \qquad
\varepsilon^2 = \frac{n}{n - 1} \sum \left( \frac{A_R}{\sum A_R} - \frac{N_R}{\sum N_R}
- \frac{A_T}{\sum A_T} + \frac{N_T}{\sum N_T} \right)^2
$$

Code: `engine/src/frames/local_normalisation.cpp`, functions `aperture_correction` and
`compute_local_normalisation`.
Starbench's derivation: the change of $\ln Q$ with the share of each star, squared and summed. A
star's own scatter that is the same in both images drops out.

The scale stays uncorrected if fewer than 10 stars enter, if they are fewer than a fifth of those
that meet the first two conditions, or if $Q$ lies outside 1/1.1 to 1.1.

## Edge cases

- **NaN and infinity.** They do not count in any median, scale or background.
- **Median of 0 or below.** `multiplicative` and `multiplicative_with_scaling` stop with an error
  that names the frame. For flats this points to a wrong bias or dark.
- **No spread.** If the scale of a frame or of the reference is 0, the normalisations with scaling
  stop with an error that names the frame.
- **Too few samples for a background.** If the frame has one cell only, or no cell with enough
  samples, the scale is that of the samples as they are.
- **Missing local data.** If a frame has no data and the samples or the rejection are to take the
  map, Integration stops. With `local_fallback` it warns and normalises every frame globally,
  additively with scaling in place of `local`. Without that switch Preprocessing leaves the frame
  out.
- **Local data that do not fit.** Data for another frame, size, reference or grid, a value that is
  not finite, or a brightness scale that is not above 0 everywhere stop Integration with an error.
- **Local data marked invalid.** The frame is left out. If it is the reference you chose, or if no
  frame has valid data, Integration stops with an error.
- **Drizzle Integration** takes no local normalisation; `local` and local data are errors.
- **Values outside 0 to 1.** A normalised sample can fall outside.

What Local Normalisation does with a frame that it cannot measure is described with
[the procedure](../procedures/local_normalisation.md).

## Accuracy

The model is computed on the CPU. The results have the same bits with any number of threads and any
memory budget (`tests/integration_test.cpp`, `tests/local_normalisation_test.cpp`,
`tests/frame_combination_test.cpp`).

| Kernel | Used by | Agreement with the CPU |
|---|---|---|
| `engine/src/frames/integration.comp` | Integration and Masters, which apply the normalisation to each sample on the device | bit-equal; `tests/integration_gpu_test.cpp` compares each global normalisation and the local map, `tests/frame_combination_gpu_test.cpp` those of Masters |

Medians, scales, backgrounds, star ratios and the frames that Local Normalisation writes are
computed on the CPU only. Drizzle Integration applies the normalisation on the CPU as well, except
in its first result, which a device can combine with the same kernel.

On synthetic frames `tests/integration_test.cpp` allows an error of 2 % for the factors of
`additive_with_scaling`. `tests/local_normalisation_test.cpp` allows 0.3 % for a brightness scale
that is the same everywhere, also with stars 0.6 to 1.6 times as wide as in the reference, and 0.6 %
at the corners for one that changes across the frame by 9.2 %.

The normalisation scale is not a sharp line. The offsets follow a round Gaussian brightening of the
sky by a share that depends on its standard deviation:

| Standard deviation in units of $S$ | 1/8 | 1/4 | 1/2 | 1 | 2 |
|---|---|---|---|---|---|
| Share that is matched to the reference | 2 % | 11 % | 52 % | 86 % | 97 % |

This was measured once, with $q = 4$ and without the outlier test;
`tests/local_normalisation_test.cpp` allows a range around each share.

## Sources

- [S1] S. B. Howell, "Handbook of CCD Astronomy", 2nd edition, Cambridge University Press 2006,
  chapter 4. Used for: normalising by location and scale against a reference frame.
- [S2] National Optical Astronomy Observatory, help text "imcombine", its scale and zero options,
  https://iraf.readthedocs.io/en/latest/tasks/images/immatch/imcombine.html, read 2026-12-12. Used
  for: the same.
- [S3] Pleiades Astrophoto, reference documentation of the tool ImageIntegration of PixInsight,
  section "Image Normalization", generated 2014-02-18,
  https://pixinsight.com/doc/tools/ImageIntegration/ImageIntegration.html, no longer served there;
  equation 39 read 2026-12-11 in the copy of 2024-02-28 at https://web.archive.org. Used for: a
  normalisation of its own for the rejection, and multiplicative normalisation with scaling.
- [S4] R. G. Keys, "Cubic convolution interpolation for digital image processing", IEEE Transactions
  on Acoustics, Speech, and Signal Processing 29 (1981), 1153-1160. Used for: the cubic convolution
  between the cells of the background.
- [S5] F. Mosteller and J. W. Tukey, "Data Analysis and Regression", Addison-Wesley 1977. Used for:
  the biweight midvariance.
- [S6] P. J. Rousseeuw and C. Croux, "Alternatives to the Median Absolute Deviation", Journal of the
  American Statistical Association 88 (1993), 1273-1283. Used for: the scale from the MAD.
- [S7] T. C. Beers, K. Flynn and K. Gebhardt, "Measures of location and scale for velocities in
  clusters of galaxies - A robust approach", The Astronomical Journal 100 (1990), 32, equation
  9. Used for: the form of the biweight midvariance.
- [S8] Pleiades Astrophoto, class reference of LocalNormalizationData, documentation of PixInsight,
  https://pixinsight.com/developer/pcl/doc/html/classpcl_1_1LocalNormalizationData.html. Used for:
  the local map with a coarse grid of offsets, a cubic B-spline and a scale from star photometry.
- [S9] D. M. Bramich et al., "Difference image analysis: extension to a spatially varying
  photometric scale factor and other considerations", MNRAS 428 (2013), 2275-2289,
  https://arxiv.org/abs/1210.2926. Used for: photometric scale and sky that change across a frame.
- [S10] J.-L. Starck, F. Murtagh, B. Pirenne and M. Albrecht, "Astronomical image compression based
  on noise suppression", Publications of the Astronomical Society of the Pacific 108 (1996), 446.
  Used for: medians of growing size.
- [S11] J.-L. Starck, F. Murtagh and J. Fadili, "Sparse Image and Signal Processing", Cambridge
  University Press 2010. Used for: the same.
- [S12] E. Bertin and S. Arnouts, "SExtractor: Software for source extraction", Astronomy and
  Astrophysics Supplement Series 117 (1996), 393-404. Used for: robust statistics in the cells of a
  grid.
- [S13] M. Unser, "Splines: a perfect fit for signal and image processing", IEEE Signal Processing
  Magazine 16 (1999), 22-38. Used for: the interpolating cubic B-spline.
- [S14] M. P. Maples, D. E. Reichart et al., "Robust Chauvenet Outlier Rejection", The Astrophysical
  Journal Supplement Series 238 (2018), 2. Used for: the rejection of star ratios.
- [S15] P. B. Stetson, "On the growth-curve method for calibrating stellar photometry with CCDs",
  Publications of the Astronomical Society of the Pacific 102 (1990), 932. Used for: the aperture
  correction.
- [S16] J. Conejero, E. L. Radice and R. Sartori, "New Image Weighting Algorithms in PixInsight",
  PixInsight Reference Documentation, Pleiades Astrophoto 2022,
  https://pixinsight.com/doc/docs/ImageWeighting/ImageWeighting.html (read 2026-12-11). Used for:
  the region in which a star is measured, the most stars and the saturation level.
- [S17] F. R. Hampel, "The Influence Curve and its Role in Robust Estimation", Journal of the
  American Statistical Association 69 (1974), 383-393. Used for: the scale from the MAD.
