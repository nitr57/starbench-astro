<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Selection

`star_selection` · Menu: Selection · Linear data: either · GPU: CPU only

Star Selection finds the stars of an image and selects them, each with its halo and a soft edge. The
image itself stays as it is; the result is a mask image or the selection of the image.

## When to use it

- You want to stretch, sharpen or reduce noise without touching the stars. Select them with
  **Invert**, so that everything except the stars is selected.
- You want to work on the stars alone, for example to make them less colourful with
  [Saturation](saturation.md).
- The image may be linear or stretched. The noise and the shape of the stars are measured in the
  image itself.
- To select by brightness or colour, whatever the shape, take
  [Range Selection](brightness_selection.md). It also takes in nebulae and galaxy cores as bright as
  the stars.
- Small sharp knots of nebulae and the nuclei of small galaxies can still be taken for stars. Look at
  the preview, and take such places out of the selection with the tools of
  [Selections and tools](../user/selections-and-tools.md).

## In the program

Open the window with Selection › Select Stars... or with the entry **Star Selection** in the group
Selection of the Process menu or in the Processes panel. The process reads the image as its layers
show it together, not the active layer alone.

Above the settings, **Result** says what Apply makes:

- **Make a mask image** (the default) leaves the target as it is and opens a grey image named after
  the target with `_star_mask`. It is white where the process would select. You can work on it as on
  any image. Drag it by its name onto a layer in the Layers panel to make it the mask of that layer,
  or with Shift held onto an image window to make it the selection of that image. Both need an image
  of the same width and height.
- **Select in the target image** makes the selection at once; the button is then called **Select**.
  **New selection** says how it combines with a selection the image already has: replace it, add to
  it, subtract from it or intersect with it. The field is greyed out while the image has no selection,
  and with **Make a mask image**.

The preview shows the new selection as a tint over the image, in both cases. It is always computed on
the whole image at full resolution, because the process finds stars of a few pixels.

Star Selection cannot be an adjustment layer and does not act on several layers at once.

## Parameters

<!-- BEGIN GENERATED PARAMETERS star_selection -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Faintest star | `faintest` | Stars | real number from 2 to 100 sigma | `5` sigma | How far above the noise the peak of a star must stand to be found, in noise widths. Lower values find fainter stars; below about 4, spots of noise are taken for stars too. |
| Largest star | `largest` | Stars | whole number from 4 to 128 px | `16` px | Size in pixels up to which bright spots are looked at as stars. Larger spots count as extended objects, unless they are round as a bright star or thin as its spikes; raise it for images with large stars (long focal length, poor seeing). |
| Growth | `growth` | Selection | real number from 0 to 4 | `0.5` | Widens the selection around each star by this fraction of the star's radius, so that larger, brighter stars get wider margins. 0 selects the stars and their halos as they were found. |
| Softness | `softness` | Selection | real number from 0 to 50 px | `3` px | Width of the soft edge around each star, in pixels: the selection falls from full to none over this distance. 0 gives hard edges. |
| Invert | `invert` | Selection | `true` or `false` | `false` | Selects everything except the stars, to protect them. |
| Compactness | `compactness` | Fine tuning | real number from 0 to 1 | `0.3` | How much of its light above the surroundings a spot must have in small structures to count as a star (0 to 1). Higher values leave out more galaxy cores and nebula knots, and also more of the largest stars; 0 takes every spot. |

<!-- END GENERATED PARAMETERS star_selection -->

- **Faintest star** is compared with the noise at the place of the star. In a linear image it is higher
  in bright nebulae than in the dark sky.
- **Growth** and **Softness** add up. Growth moves the edge outwards by a share of the size of each
  star, and Softness lays a transition of the same width around every star outside that edge.
- **Growth** at 0 still selects the halos that were found.
- **Largest star** also limits how far a halo is followed, see $2^K$ [below](#mathematics).

## Method

Steps 1 to 6 find the stars. They are the same for every part of the program that looks for stars,
and [Star detection](../methods/star-detection.md) describes them with their formulas.

1. The image is reduced to its brightness and split into structures by size.
2. The noise is measured for dark and bright surroundings separately.
3. Peaks above the noise are found, each with the region of pixels that belongs to it.
4. Regions that are part of something larger (**Compactness**), or wide and elongated, are left out.
5. The profile of each remaining peak is compared with those of the clear stars of the image.
6. The pieces of diffraction spikes are given to their star.

   Code: `engine/src/stars/star_detection.cpp`, function `find_star_candidates`.

7. The halo of each star is measured. From the edge of its region outwards, the brightness is
   followed on 16 rays until it no longer falls.

   Code: `engine/src/processes/star_selection.cpp`, function `halo_radius`.

8. The regions and halos, widened by **Growth**, form the core, which is selected fully.

   Code: `engine/src/processes/star_selection.cpp`, function `stamp_disk`, type `StarSelection`.

9. Around the core the weight falls to 0 over the width **Softness**. **Invert** swaps selected and
   not selected.

   Code: `engine/src/processes/star_selection.cpp`, type `StarSelection`, function `compute`.

## Mathematics

The parameters `faintest`, `largest` and `compactness` act in the search. They are $t$, $L$ and $q$ on
the page [Star detection](../methods/star-detection.md#symbols). This page continues with the regions
found there. The table holds for this page; some letters, such as $n$, $s$, $w$ and $z$, stand for
something else on that one.

| Symbol | Meaning |
|---|---|
| $c_0(x)$ | brightness of pixel $x$: the luminance of an image of three or more channels, else the first channel |
| $\sigma(x)$ | noise of the detail plane at pixel $x$, see [Noise by brightness](../methods/star-detection.md#noise-by-brightness) |
| $F$ | footprint level in noise widths, $\max(\frac{3}{2}, \frac{t}{2})$, see [Peaks and regions](../methods/star-detection.md#peaks-and-regions) |
| $J$, $K$ | numbers of smoothings, from `largest`, see [The scales of stars](../methods/star-detection.md#the-scales-of-stars) |
| $R$, $N$ | region of a star, and its number of pixels |
| $\partial R$ | pixels of $R$ on its edge: one of the 4 edge neighbours is outside $R$, or the pixel is on the border of the image |
| $z$ | centroid of the star: mean position of the pixels of $R$ |
| $\rho$ | radius of the region, in pixels |
| $i$ | distance from the centroid along the rays, in whole pixels |
| $m(i)$, $n(i)$ | brightness and noise at the distance $i$ |
| $i'$ | the distance with which $i$ is compared |
| $i_{\text{end}}$ | last distance of the profile |
| $f$ | factor from the noise $\sigma$ to the least fall that counts |
| $e_{1,J}$ | noise factor of the detail plane $c_1 - c_J$, see [The noise of several layers together](../methods/starlet-transform.md#the-noise-of-several-layers-together) |
| $H$ | radius of the halo, in pixels |
| $a$ | extent of the star, in pixels |
| $g$ | parameter `growth`: 0 to 4, default 0.5 |
| $s$ | parameter `softness`: 0 to 50 pixels, default 3 |
| $B(p, r)$ | pixels whose centre lies within the distance $r$ of the point $p$ |
| $C$ | core: the pixels that are selected fully |
| $d(x)$ | distance of pixel $x$ from the core, in pixels |
| $u$ | $d(x)$ as a share of the softness |
| $w(x)$ | weight of pixel $x$ in the selection, from 0 to 1 |

**The halo.** The region of a star has the radius of the circle with the same area:

$$
\rho = \sqrt{\frac{N}{\pi}}
$$

Code: `engine/src/processes/star_selection.cpp`, type `StarSelection`, function `compute`.
Starbench's derivation: from the area $\pi \rho^2$ of a circle.

For each whole distance $i$ from $\lceil \rho \rceil$ to $2^K$, 16 points lie on evenly spread rays
around the centroid. The point on ray $k$ is rounded to a pixel $x_k(i)$:

$$
m(i) = \mathrm{median}_k \thinspace c_0(x_k(i)), \qquad n(i) = \mathrm{median}_k \thinspace \sigma(x_k(i))
$$

Code: `engine/src/processes/star_selection.cpp`, functions `halo_radius` and `median_of`.
Starbench's choice: the median ignores diffraction spikes and neighbouring stars that lie on a few of
the rays.

Points outside the image and samples without a finite value are left out. The profile ends at
$i_{\text{end}}$, the distance before the first one at which fewer than 8 points remain. It starts at
the edge of the region, so a star whose core has no values has a halo too. Of an even number of
values the median is the [upper of the two middle
ones](../methods/robust-statistics.md#median-one-of-the-two-middle-values).

The halo ends at the first distance $i \ge \lceil \rho \rceil$ from which the brightness falls no
further than the noise explains, out to twice that distance:

$$
H = \min \lbrace i \ge \lceil \rho \rceil : m(i) - m(i') \le f \thinspace n(i') \rbrace, \qquad
i' = \min(2i, i_{\text{end}})
$$

Code: `engine/src/processes/star_selection.cpp`, function `halo_radius`.
Starbench's choice: the halo so ends at a flat sky as well as on the slowly changing light of a galaxy
on which the star stands. Starting at $\rho$, the flat top of a clipped star does not end it.

If no distance before $i_{\text{end}}$ fulfils this, $H$ is the larger of $\lceil \rho \rceil$ and
$i_{\text{end}}$. The factor is

$$
f = F \thinspace \frac{\sqrt{2} \cdot 1.2533}{\sqrt{16}} \thinspace
\frac{1}{e_{1,J}}
$$

Code: `engine/src/processes/star_selection.cpp`, type `StarSelection`, function `compute`;
`engine/src/multiscale/starlet.cpp`, function `starlet_band_noise_factor`.
Starbench's derivation: the code assumes Gaussian noise that is independent from pixel to pixel. The
last fraction turns the noise of the detail plane, which holds the starlet layers 1 to $J - 1$, into
that of one pixel. The
[median of 16 such values](../methods/robust-statistics.md#error-of-a-median) has $1.2533/\sqrt{16}$
of the noise of one pixel, and the difference of two medians $\sqrt{2}$ times that.

**The extent** is at least the radius of the region and at most three times it:

$$
a = \min(\max(H, \rho), 3 \rho)
$$

Code: `engine/src/processes/star_selection.cpp`, type `StarSelection`, function `compute`.
Starbench's choice: the code gives no reason for the limit of three.

A piece of a diffraction spike has no halo of its own; its extent is $\rho$.

**The core** is the union over all stars and spike pieces of

$$
C_{\text{star}} = R \cup \bigcup_{p \in \partial R} B(p, g a) \cup
\begin{cases}
B(z, (1 + g) a) & a > \rho \cr
\emptyset & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/star_selection.cpp`, function `stamp_disk`; the same file, type
`StarSelection`, function `compute`.
Starbench's choice: the cores of all stars are selected fully, and bright stars with their larger
extents get wider margins.

**The soft edge.** With $d(x)$, the exact [distance from the
core](../methods/morphology.md#distance-from-a-set),

$$
u = \frac{d(x)}{s}, \qquad
w(x) = \begin{cases}
1 & d(x) = 0 \cr
1 - (3u^2 - 2u^3) & 0 < d(x) < s \cr
0 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/star_selection.cpp`, type `StarSelection`, function `compute`;
`engine/src/multiscale/morphology.cpp`, function `nearest_set_pixels`.
Source: [S1], through `nearest_set_pixels`, for the distance. The cubic step is that of
[Mixing and tone range](../methods/mixing-and-tone-range.md#the-weight-of-a-value), where its source is
named; here it makes the edges soft.

With `invert` the result is $1 - w(x)$. The weights are computed in double precision and rounded once
to a 32-bit float.

What the tests check of the search is on the page
[Star detection](../methods/star-detection.md#accuracy). `tests/star_selection_test.cpp` also checks that
the inverted and the plain selection add up to 1 within the rounding, that a softness of 0 gives only
the weights 0 and 1, and that the selection with growth 2 contains the one with growth 0. On stars with
wide wings it compares the halos with those found from the known noise of a pixel: on average they
agree within a tenth.

## Edge cases, NaN and colour

- NaN: samples without a value and infinite samples take no part in the search and are never part of a
  star. They get a weight by their distance from the core as every other pixel does, so one inside a
  selected halo is selected.
- Values outside 0 to 1: nothing is clipped and nothing refused. Heights are compared with the noise,
  not with fixed levels.
- Colour, alpha and further channels: an image of three or more channels is searched in the luminance
  of its first three. An image of one or two channels is searched in its first. Other channels are
  not looked at.
- Selection and mask: a selection on the image does not limit the search. With **Select in the target
  image** the new selection combines with it as **New selection** says.
- An image without stars: nothing is selected, and with **Invert** everything.

## GPU

<!-- BEGIN GENERATED GPU star_selection -->

The process runs on the CPU only.

<!-- END GENERATED GPU star_selection -->

There is one computation, on the CPU, whichever device is chosen; see
[GPU exactness](../methods/gpu-exactness.md). The result is the same with any number of threads.

## From the command line and Python

- `starbench-cli apply star_selection input.xisf mask.xisf --faintest 4` writes the selection as a grey
  image; see [Command line](../cli.md).
- `starbench.star_selection(image, faintest=4)` turns the image given into the selection, a grey image.
  To keep the image and select in it, use `document.select("star_selection")`; see
  [Python](../python.md).

## Sources

- [S1] P. F. Felzenszwalb and D. P. Huttenlocher, "Distance transforms of sampled functions", Theory of
  Computing 8 (2012), 415-428. Used for: the distance from the core.

The search for the stars has sources of its own, listed on the page
[Star detection](../methods/star-detection.md#sources), and that of the cubic step on the page
[Mixing and tone range](../methods/mixing-and-tone-range.md#sources). The halos and the core are
Starbench's own; the code names no source for them.

## See also

- [Range Selection](brightness_selection.md), to select by brightness or colour
- [Morphological Filter](morphological_filter.md), to grow or shrink a mask image
- [Halo Removal](halo_removal.md) and [Faint Stars](faint_stars.md), which work on stars directly
- [Selections and tools](../user/selections-and-tools.md)
- [Star detection](../methods/star-detection.md)
