<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Compact sources

Used by: [Faint Stars](../processes/faint_stars.md),
[Multiscale Detail](../processes/multiscale_detail.md) (for its noise reduction and for Protect stars)

This method separates the stars and small bright knots of an image from everything larger. The
result is a picture of the stars alone, nearly free of noise. Faint Stars lifts the stars in it;
Multiscale Detail subtracts it, so that stars neither lose light to the noise reduction nor are
strengthened together with a nebula.

## Symbols

| Symbol | Meaning |
|---|---|
| $x$ | the plane: one channel, or a brightness or colour plane made from three |
| $j$ | number of a layer of the [starlet transform](starlet-transform.md), counted from 0 for the finest |
| $w_j$, $c_j$ | detail layers and smoothed planes of $x$ |
| $\sigma$ | noise of one sample of $x$, as a standard deviation |
| $\sigma_j$ | noise of layer $j$, $\sigma e_j(b)$, with $b$ the [width of the blur](noise-estimation.md#differences) of the noise in pixels |
| $F$ | factor for noise that grows with the light, see [Noise estimation](noise-estimation.md#noise-that-grows-with-the-brightness) |
| $M_j$ | support: 1 where layer $j$ holds significant structure, else 0 |
| $E$ | estimate of the plane without its noise |
| $v_j$, $d_5$ | detail layers and last smoothed plane of $E$ |
| $E_{\min}$ | floor of the estimate |
| $S_0$ | what is brighter than its surroundings in $E$ |
| $m_r$ | median over a disc of radius $r$ |
| $R$ | radius of a source, in pixels |
| $W$ | window around the sources, from 0 to 1 |
| $S_1$, $S_s$ | sources in the window, sharp and smoothed |
| $D$ | distance of a sample from the nearest centre of a source, in pixels |
| $\kappa$ | core weight: 1 at the centre of a source, near 0 from 2 pixels on |
| $u$ | share of the sharp sources in the model |
| $S$ | the model of the compact sources |

## Step 1: the image without its noise

Stars must keep their full height in the model, faint ones too. A plain threshold takes part of
their light. The method therefore first marks where each of the layers 0 to 4 holds structure that
is clearly above the noise:

$$
M_j = \begin{cases}
1 & \lvert w_j \rvert \ge 3 \sigma_j F \cr
0 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/multiscale/support_estimate.cpp`, function `support_estimate`.
Source: [S1] and [S2]; 3 noise widths and 5 layers are Starbench's choice: 3 keeps almost all noise
out.

The first estimate consists of the marked coefficients and the large-scale remainder,
$E = c_5 + \sum_{j=0}^{4} M_j w_j$. It is then split into layers itself. Whatever it lacks at the
marked places is added, three times in a row:

$$
E \leftarrow \max\left(E + (c_5 - d_5) + \sum_{j=0}^{4} M_j (w_j - v_j), E_{\min}\right)
$$

Code: `engine/src/multiscale/support_estimate.cpp`, function `support_estimate`.
Source: [S1] and [S2] for the repeated correction and the limit from below; three rounds and the
floor $E_{\min}$, the smallest sample of $c_2$, are Starbench's choice: the estimate cannot fall below
the darkest place of the lightly smoothed image.

After the rounds the estimate has nearly the coefficients of the image at the marked places, and is
smooth elsewhere.

## Step 2: what is brighter than its surroundings

Four medians, each over a larger disc than the one before, take the stars out of the estimate. The
difference holds what is brighter than its surroundings and up to about 16 pixels across:

$$
S_0 = \max(0, E - m_8(m_4(m_2(m_1(E)))))
$$

Code: `engine/src/multiscale/compact_sources.cpp`, function `compact_source_model`.
Source: [S3], through `for_each_median_layer` in `engine/src/multiscale/median_wavelet.cpp`; the
limit at 0 is Starbench's choice: the model is to hold light and no dark rings.

The medians are those of one disc, described in [Multiscale median](multiscale-median.md).

## Step 3: the centres

$S_0$ also holds bright ridges of a nebula. Only what has a peak counts as a source. A sample is a
centre if in layer 1 or layer 2 (structures of 2 to 4 and 4 to 8 pixels) it is the largest of the
3 x 3 samples around it and

$$
w_j > 3.5 \sigma_j F
$$

Code: `engine/src/multiscale/compact_sources.cpp`, function `compact_source_model`.
Starbench's choice: the 3.5 noise widths were chosen on made-up star fields; the finest layer, which
holds most of the noise, is not used.

## Step 4: the size of each source

Around each centre the mean of $S_0$ is taken in rings one pixel wide. The radius $R$ of the source
is the first ring, from 1 pixel on, for which one of these holds:

- its mean is below $0.5 \sigma F$, with $F$ at the centre: the star has faded into the noise;
- its mean is above that of the ring inside it: another source begins;
- it holds no sample with a value.

If none does, $R$ is 24 pixels. The window $W$ is 1 within $R + 1$ pixels of a centre and 0
elsewhere, smoothed once with the first step of the starlet transform so that it has a soft edge.

Code: `engine/src/multiscale/compact_sources.cpp`, function `compact_source_model`, function
`ring_offsets`.
Starbench's choice: the limits were chosen on made-up star fields.

$\sigma$ is the measured noise of one sample, not what the noise of the finest layer would give for
white noise, $\sigma_0 / e_0(0)$. For noise blurred by a width of 1 pixel that would be only about 0.47
of $\sigma$ (`engine/src/multiscale/compact_sources.h`).

## Step 5: the model

Inside the window the sources are kept sharp where they stand well above the noise, and smoothed
where they are faint:

$$
S_1 = S_0 W, \qquad \kappa = \exp\left(-\frac{D^2}{2 \cdot 0.7^2}\right)
$$

$$
u = \max\left(\min\left(\frac{S_s}{3 \sigma F}, 1\right), \kappa\right), \qquad
S = u S_1 + (1 - u) S_s
$$

Code: `engine/src/multiscale/compact_sources.cpp`, function `compact_source_model`.
Starbench's choice: the smoothed form keeps the noise of faint stars out of the model, while $\kappa$
keeps the centre of every source sharp; the constants were chosen on made-up star fields.

$S_s$ is $S_1$ smoothed once with the first step of the starlet transform. $S$ is at least 0
everywhere, and 0 away from the sources. The difference $x - S$ holds the nebulae, the sky and the
noise.

## How the processes use it

- **Multiscale Detail** reduces the noise in $x - S$, and leaves the share $\kappa$ of it at the
  centre of each star. With Protect stars (`protect_stars`) it strengthens only $x - S$. When it
  treats the colour, a star can be above or below its surroundings in a colour plane. The model is
  then that of the plane less that of its negative, and $\kappa$ is the larger of the two
  (`signed_source_model` in `engine/src/processes/multiscale_detail.cpp`).
- **Faint Stars** takes the samples with $\kappa = 1$ as candidates for stars, checks each one, and
  adds a multiple of $S$ around those that pass. Its page describes the checks.

## Edge cases

- Samples that are NaN or infinite take no part in any step; $S$ and $\kappa$ are 0 there.
- Close stars in a dense field share one window.
- A small bright knot of a nebula looks like a star to this method and is part of the model.
- What is wider than about 16 pixels is held only in part, very wide saturated stars among it.
- If the plane has no noise, every detail counts as significant. $u$ is then 1 where $S_s$ is above
  0. Faint Stars lifts nothing in this case.
- A plane without sources gives $S = 0$.

## Accuracy

Each step is computed in double precision and its result stored as 32-bit floats, running sums among
them. On a made-up field
of stars over a nebula `tests/multiscale_building_blocks_test.cpp` checks that stars higher than 50
noise widths keep 85 to 105 per cent of their light in the model, and that the model is below a
tenth of the noise on average away from the stars.

In Multiscale Detail a GPU device can compute the largest median of the method, with the bits of the CPU
([Multiscale median](multiscale-median.md#accuracy)). Everything else runs on the CPU.

## Sources

- [S1] J.-L. Starck, F. Murtagh and A. Bijaoui, "Multiresolution support applied to image filtering
  and restoration", Graphical Models and Image Processing 57 (1995), 420-431. Used for: step 1.
- [S2] J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer
  (2006), chapter 6. Used for: step 1.
- [S3] J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The Multiscale
  Approach", Cambridge University Press (1998), chapter 1. Used for: the medians of step 2.
- J.-L. Starck, M. Elad and D. L. Donoho, "Image decomposition via the combination of sparse
  representations and a variational approach", IEEE Transactions on Image Processing 14 (2005),
  1570-1582. Used for: the idea of separating point-like from extended content. Steps 2 to 5 are
  Starbench's own construction.
