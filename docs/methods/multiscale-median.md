<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Multiscale median

Used by: [Dark Structure Enhancement](../processes/dark_structure_enhancement.md),
[Multiscale Detail](../processes/multiscale_detail.md),
[Dynamic Range Compression](../processes/dynamic_range_compression.md),
[Gradient Removal by Reference](../processes/reference_gradient_removal.md),
[Faint Stars](../processes/faint_stars.md),
[Masters](../procedures/masters.md)

The multiscale median splits an image into layers of details of different sizes, as the [starlet
transform](starlet-transform.md) does, but with medians in place of weighted means. A median ignores
a star that fills less than half of its disc, so the star does not leak into the larger layers and
strengthening a layer draws a much weaker dark ring around it, or none.

## Symbols

| Symbol | Meaning |
|---|---|
| $i$ | number of a layer, counted from 0 for the finest |
| $J$ | number of layers |
| $c_0$ | the plane that is split |
| $c_i$ | the plane after $i$ steps |
| $w_i$ | detail layer $i$ |
| $r$ | radius of a median, in pixels |
| $dx$, $dy$ | distance from the sample at the centre of a disc, across and down, in pixels |
| $D(q)$ | disc: the samples with $dx^2 + dy^2 \le q$ |
| $\mathrm{med}$ | median: the middle one of the sorted values; for an even count the mean of the two middle ones |
| $M_r$ | one median step of radius $r$ |
| $m_i$ | median residual: what the median step takes away from $c_i$ |
| $n_i$ | noise of $m_i$ |
| $h_i$ | smoothing of step $i$ of the starlet transform |
| $s$ | spacing of the samples in the form for a superbias |

## The median over a disc

At each sample the step takes the median of the samples in a round area about it. It exists in two
forms. The first is the mean of the medians of two discs of slightly different size:

$$
M_r(c) = \tfrac{1}{2}\left(\mathrm{med}_{D(r^2)} \thinspace c + \mathrm{med}_{D(r^2 + r)} \thinspace c\right)
$$

Code: `engine/src/multiscale/median_transform.cpp`, function `median_scale`, type `Discs`;
`engine/src/multiscale/median_transform.h`, type `MedianDiscs`.
Source: [S1] for a median whose size doubles from scale to scale; the mean over two discs is
Starbench's choice: the result stands between the two discs and depends less on the square grid than
either alone.

The larger disc holds exactly the offsets closer than $r + 1/2$, since $(r + 1/2)^2 = r^2 + r + 1/4$
and $dx^2 + dy^2$ is a whole number. The second form is the median of a single disc:

$$
M_r(c) = \mathrm{med}_{D(r^2 + r/2)} \thinspace c
$$

Code: `engine/src/multiscale/median_transform.cpp`, function `median_scale`, type `Discs`;
`engine/src/multiscale/median_transform.h`, type `MedianDiscs`.
Source: [S1] for a median whose size doubles from scale to scale; the disc between the two above is
Starbench's choice: beside a bright star the two discs hold different shares of its wing, and the
mean of their medians rises further above the sky than one median does.

## The median transform

The layers are built one after the other, each from the result of the one before:

$$
c_{i+1} = M_{2^i}(c_i), \qquad w_i = c_i - c_{i+1}, \qquad c_0 = w_0 + \dots + w_{J-1} + c_J
$$

Code: `engine/src/multiscale/median_wavelet.cpp`, function `for_each_median_layer`;
`engine/src/multiscale/median_wavelet.h`, function `median_layer_radius`.
Source: [S1] and [S2].

Layer $i$ holds structures about $2^i$ pixels across. Dark Structure Enhancement uses at most 9
layers, up to a radius of 256 pixels; Dynamic Range Compression and the form for a superbias go
further. What this does to an image:

- A star, or anything else that covers less than half of the disc, is gone from $c_{i+1}$ and stands
  in $w_i$.
- A star whose light falls off from its centre gives no negative coefficient, so there is no dark
  ring in the layer.
- A straight edge and an even slope stay as they are.
- Only what is darker than most of its surroundings gives negative coefficients. That is what a dark
  nebula is.

## The median-wavelet transform

The median-wavelet transform keeps the smooth layers of the starlet transform and uses the median
only to find what must stay out of the smoothing. The median residual

$$
m_i = c_i - M_{2^{i+1}}(c_i)
$$

Code: `engine/src/multiscale/median_wavelet.cpp`, function `for_each_median_layer`;
`engine/src/multiscale/median_wavelet.h`, function `median_layer_radius`.
Source: [S2] for the median-wavelet transform; the radius $2^{i+1}$ is Starbench's choice: it is the
reach of the smoothing $h_i$.

is large at stars, bright cores and narrow dark lanes. Its noise $n_i$ is 1.4826 times the median
absolute deviation of $m_i$ over the plane. It is measured again from the samples within three noise
widths of their median until the result settles, at most ten times (`clipped_background` in
`engine/src/statistics.cpp`; see
[Robust statistics](robust-statistics.md#clipped-median-and-noise)). Where the residual exceeds
three times that noise, it is taken out before the smoothing:

$$
c_{i+1} = h_i * \begin{cases}
c_i - m_i & \lvert m_i \rvert > 3 n_i \cr
c_i & \text{otherwise}
\end{cases}
\qquad w_i = c_i - c_{i+1}
$$

Code: `engine/src/multiscale/median_wavelet.cpp`, function `for_each_median_layer`.
Source: [S2] for the median-wavelet transform and [S3] for the clipping at multiples of the noise;
measuring the noise anew in each layer is Starbench's choice: it then also holds for noise that
neighbouring pixels share.

Here $h_i *$ is the smoothing of the [starlet transform](starlet-transform.md) with samples $2^i$
pixels apart. Since $c_i - m_i = M_{2^{i+1}}(c_i)$, a star is replaced by the median of its
surroundings before the smoothing can spread it. A dark lane is replaced in the same way, so its
surroundings are not darkened and it is not filled in. Where the plane is smooth, the layer is that
of the starlet transform and holds structures of $2^i$ to $2^{i+1}$ pixels. There are at most 8
layers.

A bright area larger than the disc, such as a widely saturated star, is not taken out by the median.
It stays in the smoothing, and the ring around it is nearly that of the starlet transform. For this
case the transform marks the samples with $m_i > 3 n_i$, those brighter than most of their
surroundings. Dark Structure Enhancement takes no darkening from a layer at the samples marked in
it.

## Which process uses which form

| Process or procedure | Layers | Median step |
|---|---|---|
| Dark Structure Enhancement, Layers (`layers`) set to Median-wavelet | median-wavelet | two discs |
| Dark Structure Enhancement, Layers set to Median | median | two discs |
| Multiscale Detail, Layers (`layers`) set to Median-wavelet | median-wavelet | one disc |
| Dynamic Range Compression, Smoothing (`smoothing`) set to median | median, only $c_{i+1}$ is used | two discs |
| Gradient Removal by Reference, to remove the stars before comparing | median, $c_3$ | two discs |
| Faint Stars, and Multiscale Detail for its noise reduction and star protection, through [Compact sources](compact-sources.md) | median, $c_4$ | one disc |
| Masters, for the large scale of a superbias | median, only the last plane is used | samples of a square, see below |

Which one to take where a process offers the choice:

- In Dark Structure Enhancement, Median-wavelet also finds lanes on a slope, such as a dust lane on
  the flank of a galaxy, and darkens the dark side of bright edges. Median finds only what is darker
  than most of its surroundings and leaves edges and slopes alone.
- In Multiscale Detail, Median-wavelet draws far weaker dark rings around stars than Wavelet when a
  layer is strengthened. Wavelet is faster.
- In Dynamic Range Compression, medians leave shallower dark rings around stars on the sky and keep
  sharp edges; the wavelets are faster.

Each further layer of medians takes about twice as long as the one before.

## The form for a superbias

The large-scale structure of a master bias needs no round areas. Each step takes the median over a
coarse grid of samples instead of all samples of the area:

$$
c_{i+1}(x, y) = \mathrm{med}_{\lvert k \rvert \le q, \lvert l \rvert \le q} \thinspace
c_i(x + s k, y + s l), \qquad
(q, s) = \begin{cases}
(1, 1) & i = 0 \cr
(2, 2^{i-1}) & i > 0
\end{cases}
$$

Code: `engine/src/frames/superbias.cpp`, function `median_layer`, function `median_large_scale`.
Source: [S1] and [S3] for the median transform; taking 5 x 5 spaced samples of each square is
Starbench's choice: the starlet transform spaces its samples in the same way.

Here $x$ and $y$ are column and row of the sample, and $k$, $l$ count the grid. The square is
$2^{i+1} + 1$ pixels wide. [Masters](../procedures/masters.md) describes what the result is used
for.

## Edge cases

- Samples that are NaN or infinite are left out of every median, of the smoothing and of the noise,
  and most processes keep their value. Every other sample lies in its own disc, so its median always
  exists. In the form for a superbias such a sample is filled with the median of its neighbours.
- For the disc medians the image continues beyond the border as its mirror image with the border
  sample repeated. The smoothing of the median-wavelet transform and the form for a superbias mirror
  it without repeating that sample. Both rules are explained in
  [Convolution and boundaries](convolution-and-boundaries.md).
- A disc may be larger than the image.
- In a level area every layer is 0.
- If the residual has no measurable noise ($n_i = 0$), every sample that differs from its median is
  taken out of the smoothing.

## Accuracy

Each disc median is exact at every size: it is taken from all samples of the disc, not from a
selection or a reduced copy. The disc medians are computed in double precision; the form for a
superbias keeps its planes as 32-bit floats.

For Dark Structure Enhancement, Multiscale Detail and Dynamic Range Compression a GPU device computes the
disc medians of radius 8, 16, 32 and 64, with the bits of the CPU (`tests/median_gpu_test.cpp`). It counts
the rank of every median from the samples of the disc themselves, so these medians are exact too. Below
radius 8 copying the image to the device and back takes as long as the medians on the CPU. Dynamic Range
Compression keeps its planes on the device and computes the medians of radius 1, 2 and 4 there as well, by
comparing all samples of the disc. Above 64 the kernel would need more memory for each work group than
devices offer. These medians, and those of the other processes and of Masters, stay on the CPU.
[GPU](../developer/gpu.md#medians-of-discs) describes the kernels.

## Sources

- [S1] J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The Multiscale
  Approach", Cambridge University Press (1998), chapter 1. Used for: the multiscale median
  transform.
- [S2] J.-L. Starck, F. Murtagh and J. M. Fadili, "Sparse Image and Signal Processing", Cambridge
  University Press (2010), chapter 6. Used for: transforms built on medians and the median-wavelet
  transform.
- [S3] J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer
  (2006), chapter 2. Used for: the smoothing $h_i$, clipping at multiples of the noise in detail
  layers, and the median transform in the form for a superbias.
- T. S. Huang, G. J. Yang and G. Y. Tang, "A fast two-dimensional median filtering algorithm", IEEE
  Transactions on Acoustics, Speech, and Signal Processing 27 (1979), 13-18; J. Suomela, "Median
  filtering is equivalent to sorting", arXiv:1406.1717 (2014); S. Perreault and P. Hebert, "Median
  filtering in constant time", IEEE Transactions on Image Processing 16 (2007), 2389-2394. Used for:
  computing the disc medians quickly; they do not change the result.
- G. Perrot, S. Domas and R. Couturier, "Fine-tuned high-speed implementation of a GPU-based median
  filter", Journal of Signal Processing Systems 75 (2014), 185-190. Used for: selecting the medians of
  radius 1, 2 and 4 on a GPU device; it does not change the result.
