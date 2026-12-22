<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Morphology

Used by: [Morphological Filter](../processes/morphological_filter.md),
[Unsharp Mask](../processes/unsharp_mask.md),
[Wavelet Noise Reduction](../processes/wavelet_noise_reduction.md),
[Wavelet Sharpening](../processes/wavelet_sharpening.md),
[Star Selection](../processes/star_selection.md),
[Faint Stars](../processes/faint_stars.md),
[Multiscale Detail](../processes/multiscale_detail.md),
[Integration](../procedures/integration.md),
[Masters](../procedures/masters.md),
[Selections and tools](../user/selections-and-tools.md) (growing and shrinking a selection)

Morphology works with the largest and the smallest value around each pixel, not with a mean. Bright
areas grow or shrink by a chosen number of pixels and keep their brightness and the sharpness of
their edges.

## Symbols

| Symbol | Meaning |
|---|---|
| $v(x, y)$ | sample of the plane in column $x$ and row $y$ |
| $N$ | neighbourhood: the offsets $(dx, dy)$ that are looked at, in pixels |
| $r$ | radius of the disc, in pixels |
| $q$ | half width of the square, in whole pixels |
| $\delta(v)$ | dilation: the largest value in the neighbourhood |
| $\varepsilon(v)$ | erosion: the smallest value in the neighbourhood |
| $\operatorname{open}(v)$, $\operatorname{close}(v)$ | opening and closing |
| $T(v)$ | top-hat: what is brighter than the opening |
| $s$ | $v$ lightly smoothed |
| $Z$ | a set of pixels, such as the cores of the selected stars |
| $D(x, y)$ | distance from the nearest pixel of $Z$, in pixels |

## Dilation and erosion

Dilation gives every pixel the brightest value of its neighbourhood, erosion the darkest:

$$
\delta(v)(x, y) = \max_{(dx, dy) \in N} v(x + dx, y + dy), \qquad
\varepsilon(v)(x, y) = \min_{(dx, dy) \in N} v(x + dx, y + dy)
$$

Code: `engine/src/multiscale/morphology.cpp`, function `disk_extreme`;
`engine/src/multiscale/plane_filters.cpp`, function `local_maximum`, function `local_minimum`.
Source: [S1].

Dilation makes bright areas grow and dark ones shrink; erosion does the opposite. Neighbourhoods
come in two shapes, a disc and a square:

$$
N_{\text{disc}} = \lbrace (dx, dy) : dx^2 + dy^2 \le r^2 \rbrace, \qquad
N_{\text{square}} = \lbrace (dx, dy) : \lvert dx \rvert \le q, \lvert dy \rvert \le q \rbrace
$$

Code: `engine/src/multiscale/morphology.cpp`, function `disk_extreme`;
`engine/src/multiscale/plane_filters.cpp`, function `local_extreme`.
Source: [S1].

The disc grows an area equally far in every direction. It is used by Morphological Filter, where $r$
is the parameter Radius (`radius`), and to grow or shrink a selection. $r$ need not be a whole
number. The square is used inside other processes; its work does not grow with its size.

## Opening and closing

One after the other, the two steps remove small things and leave large ones at their size:

$$
\operatorname{open}(v) = \delta(\varepsilon(v)), \qquad
\operatorname{close}(v) = \varepsilon(\delta(v))
$$

Code: `engine/src/processes/morphological_filter.cpp`, type `MorphologicalFilter`.
Source: [S1].

Opening removes bright details into which the neighbourhood does not fit, such as small stars.
Closing fills dark gaps of that kind. With the parameter Operation (`operation`) Morphological
Filter does one of the four: `dilate`, `erode`, `open` or `close`.

## Top-hat

What an opening removes can be used itself. The difference holds the small bright objects of an
image without their background:

$$
T(v) = \max(v - \operatorname{open}(s), 0)
$$

Code: `engine/src/processes/unsharp_mask.cpp`, function `bright_compact_part`, function
`smoothed_for_opening`.
Source: [S2] and [S3]; opening the smoothed $s$ in place of $v$ is Starbench's choice: single noisy
pixels then do not lower the opening.

$s$ is $v$ after the first smoothing of the [starlet transform](starlet-transform.md). Unsharp Mask
finds the stars this way, with a square of half width $q = \lceil 2 \cdot \text{radius} \rceil$ for
its deringing and of at least 8 pixels for its star protection.

## Distance from a set

For soft edges the program needs to know how far each pixel lies from the nearest selected one:

$$
D(x, y) = \min_{(x', y') \in Z} \sqrt{(x - x')^2 + (y - y')^2}
$$

Code: `engine/src/multiscale/morphology.cpp`, function `nearest_set_pixels`.
Source: [S4].

The distance is exact, not counted in steps from pixel to pixel, so edges become round. Star
Selection lets its selection fall from 1 to 0 over the distance set in Softness (`softness`).
[Compact sources](compact-sources.md) uses the distance from the centres of the stars.

## Where the square is used

| Process or procedure | Step | Half width $q$ |
|---|---|---|
| Unsharp Mask | opening for the deringing and the star protection | see above |
| Unsharp Mask, star protection | dilation of the share a star has in its pixels | 4 |
| Wavelet Noise Reduction | dilation of the places with strong details, so that their surroundings are spared | $4 \cdot 2^j$ in layer $j$, counted from 0 |
| Wavelet Sharpening | erosion of the smoothed plane, as the lower limit for dark rings | $2(2^J - 1)$ for $J$ layers (`scales`) |
| Integration, large-scale rejection | dilation of large rejected areas | the growth set, times $2^{J - 1}$ for the $J$ layers set |
| Masters, large-scale rejection of flats | dilation of large rejected areas | 4 |
| Faint Stars and Multiscale Detail, through compact sources | dilation, to find local maxima | 1 |

## Edge cases

- At the border the neighbourhood is cut off. Nothing is added from outside.
- NaN and infinite samples take no part. In Morphological Filter they keep their value.
- For a radius below 1 the disc holds only the pixel itself, and nothing changes.
- If $Z$ is empty, every distance is infinite. Star Selection selects nothing if it finds no star,
  and everything with Invert.

## Accuracy

Dilation, erosion, opening and closing are exact: every result is one of the samples of the image,
so nothing is rounded and nothing leaves its range. `tests/morphology_test.cpp` compares the disc,
the filter and the distances with a plain search of the whole neighbourhood or set.

Morphological Filter and the distances run on the CPU only. The openings of Unsharp Mask also run on
a GPU device (`engine/src/processes/unsharp_mask.comp`), bit-equal to the CPU (every NaN counts as
equal to every other NaN); the fast variant of Unsharp Mask stays within 1e-4, except, with
Brightness only, a few samples whose sharpened brightness is almost 0. See
[GPU exactness](gpu-exactness.md).

## Sources

- [S1] R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed., Pearson (2008), chapter
  9, for images with grey levels section 9.6. Used for: dilation, erosion, opening and closing.
- [S2] R. Fisher, S. Perkins, A. Walker and E. Wolfart, "Hypermedia Image Processing Reference"
  (HIPR2), University of Edinburgh (2003), "Morphology - Opening",
  <https://homepages.inf.ed.ac.uk/rbf/HIPR2/open.htm>. Used for: the opening of the top-hat.
- [S3] "Top-hat transform", English Wikipedia, <https://en.wikipedia.org/wiki/Top-hat_transform>
  (read 2026-12-20). Used for: the top-hat.
- [S4] P. F. Felzenszwalb and D. P. Huttenlocher, "Distance transforms of sampled functions", Theory
  of Computing 8 (2012), 415-428. Used for: the distance from a set.
- M. van Herk, "A fast algorithm for local minimum and maximum filters on rectangular and octagonal
  kernels", Pattern Recognition Letters 13 (1992), 517-521; J. Gil and M. Werman, "Computing 2-D
  min, median, and max filters", IEEE Transactions on Pattern Analysis and Machine Intelligence 15
  (1993), 504-507. Used for: computing the extremes quickly; it does not change the result.
