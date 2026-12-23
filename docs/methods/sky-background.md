<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Sky background

Used by: [Neutral Background](../processes/neutral_background.md),
[Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md),
[Continuum Subtraction](../processes/continuum_subtraction.md),
[Dual-Band Separation](../processes/dual_band_separation.md),
[Add Narrowband](../processes/add_narrowband.md),
[Gradient Removal](../processes/gradient_removal.md),
[Gradient Removal by Reference](../processes/reference_gradient_removal.md),
[Line Pattern Removal](../processes/line_pattern_removal.md),
[Cosmetic Correction](../procedures/cosmetic_correction.md),
[Field Illumination](../procedures/field_illumination.md),
[Statistical Stretch](../processes/statistical_stretch.md),
[Detail-Preserving Stretch](../processes/detail_preserving_stretch.md),
[Arcsinh Stretch](../processes/arcsinh_stretch.md),
[Masked Stretch](../processes/masked_stretch.md)

The sky background is the brightness an image has where it shows nothing but sky. Many processes
need this one number, and often the width of the noise around it, and they share three ways to find
it among stars and nebulae: a clipped median, the same in the cells of a grid, and the darker half
of the samples.

All three rest on the median, the middle one of the sorted samples. A few bright stars move it very
little. An object that covers much of the image does move it, and the three ways differ in what they
do about that.

## Symbols

| Symbol | Meaning |
|---|---|
| $v$ | a sample of one channel |
| $c$ | ceiling: samples above it are not measured |
| $M_j$ | the set of samples measured in round $j$ |
| $m_j$ | median of $M_j$ |
| $s_j$ | noise width of $M_j$ |
| $k$ | tolerance: how many noise widths a sample may lie from the median |
| $W$, $H$ | width and height of the image in pixels |
| $N$ | number of cells along the longer side of the image |
| $n_x$, $n_y$ | number of cells across and down |
| $x_i$ | left edge of column $i$ of the cells, in pixels |
| $m$ | median of the finite samples above 0 |
| $d$ | median of those of them at or below $m$ |
| $u$ | the smallest finite sample above 0 |
| $w$ | noise width of the sky from the darker half |
| $h$ | shadow clipping: how many noise widths below the sky black is set |
| $b$ | black point |

## The clipped median

First the median and the noise width of all samples are measured. Then samples far from the median
are left out, since they are stars, nebulae or dark borders, and both are measured again. This is
repeated until nothing changes any more. The last median is the level of the sky.

The noise width comes from the median absolute deviation (MAD), the median distance of the samples
from their median:

$$
s_j = 1.4826 \cdot \text{median}_{v \in M_j} \lvert v - m_j \rvert
$$

Code: `engine/src/statistics.cpp`, functions `range_statistics` and `clipped_background`.
Source: [S2].

For normally distributed noise this is its standard deviation. More on the median and the MAD is in
[Robust statistics](robust-statistics.md).

The first round takes every finite sample up to the ceiling. Each further round takes the samples
near the median of the round before:

$$
M_{j+1} = \lbrace v : m_j - k s_j \le v \le \min(c, m_j + k s_j) \rbrace
$$

Code: `engine/src/statistics.cpp`, function `clipped_background`;
`engine/src/processes/neutral_background.cpp`, function `background_level`;
`engine/src/processes/add_narrowband.cpp`, function `background_level`.
Source: [S1] for clipping around the median until it settles; the MAD as the width and the clipped
median as the level are Starbench's choice: the MAD is a robust measure of the width.

Each round looks at all samples again, so a sample left out in one round can come back in the next.
The rounds end when one of these holds:

- the number of samples is the same as in the round before, or their range is;
- the median moved by at most a thousandth of the noise width;
- ten rounds are done.

The three functions above follow the same steps. `clipped_background` also returns the noise width.

| Process | $k$ | $c$ |
|---|---|---|
| Neutral Background | **Tolerance** (`tolerance`) | **Ceiling** (`ceiling`) |
| Spectrophotometric Colour Calibration, when it neutralises the background | default of Neutral Background, 3 | default of Neutral Background, 1 |
| Dual-Band Separation | 3 | **Ceiling** (`ceiling`) |
| Add Narrowband, when it measures the background of its source | 3 | 1 |
| Continuum Subtraction | 3 | none |

Several noise measures use the same clipping and keep only the width, not the level. They are on the
page [Noise estimation](noise-estimation.md).

### When it fails

The clipped median finds the sky as long as sky is what most samples show. A nebula that fills more
than about half of the measured area becomes the background itself. Two settings of Neutral
Background help. A lower ceiling leaves the nebula out if it is clearly brighter than the sky. A
rectangle on a dark patch leaves out everything else.

### Measuring in a rectangle

Neutral Background, Spectrophotometric Colour Calibration and Masked Stretch can measure the sky in
a rectangle in place of the whole image: **Measured on** (`background_area`) with **Left**,
**Top**, **Width** and **Height** (`area_left`, `area_top`, `area_width`, `area_height`). A width or
height of 0 reaches to the edge of the image. Only the measurement is restricted; the correction
or the stretch still acts on the whole image.

Code: `engine/src/processes/background_area.h`, functions `background_area_in` and `area_samples`.

## In the cells of a grid

Where the background changes over the image, one number is not enough. The image is then divided
into nearly square cells, and each cell gets its own level. The surface through these levels is
described in [Background surfaces](background-surfaces.md).

The longer side gets $N$ cells, the shorter one as many as keep the cells close to square, but at
least one and at most one per pixel:

$$
n_x = \min\left(\max\left(\text{round}\left(\frac{N W}{\max(W, H)}\right), 1\right), W\right),
\qquad x_i = \left\lfloor \frac{i W}{n_x} \right\rfloor
$$

Code: `engine/src/processes/background_cells.cpp`, functions `cell_grid`, `cells_along` and `edges`.
Starbench's choice: whole pixels in every cell, with cells that differ by at most one pixel in
size.

The same holds for $n_y$ and the rows, with $H$ in place of $W$.

In each cell the clipped median is measured with the formulas above, with three differences:

- There is no ceiling.
- A sample that was left out stays out.
- If fewer than half of the pixels of the cell are left in the end, the cell has no level. Something
  other than sky covers most of it.

In Gradient Removal two settings decide which cells are measured at all. With **Background
sampling** (`sampling`) set to the inside or the outside of the selection, only the pixels there
count, also for the rule of the half, and a cell with fewer than half of its pixels there has no
level. **Excluded sampling cells** (`excluded_cells`) names cells that get no level in any case.

Code: `engine/src/processes/background_cells.cpp`, function `clipped_cell_measure`.
Source: [S1] for the background in a mesh of cells; the rule for cells without a level is
Starbench's choice: such a cell shows more object than sky.

The rounds end when no sample was left out, when the median moved by at most a thousandth of the
noise width, or after ten rounds. The noise width of the cell is that of the samples left at the
end.

| Where | $N$ | $k$ |
|---|---|---|
| Gradient Removal, polynomial | **Samples across** (`samples_across`) | **Tolerance** (`tolerance`) |
| Gradient Removal, flexible surface | 64 | **Tolerance** (`tolerance`) |
| Line Pattern Removal, and Cosmetic Correction when it removes a line pattern | the longer side divided by **Background scale** (`background_scale`, in Cosmetic Correction `line_scale`), rounded, at least 2 | 3 |
| Field Illumination | set by its grid of cells; described on its page | its tolerance |

Gradient Removal by Reference uses the same grid but takes the mean of each cell, after the pixels
near stars have been left out. A mean lets faint stars add their light to image and reference
alike.

A tolerance much below 2 would not work in cells. Each round narrows the range, and what is left has
a smaller noise width than before, until fewer than half of the samples remain. Gradient Removal
therefore takes no tolerance below 2.

## From the darker half

Stars and nebulae are all brighter than the sky. The samples darker than the median are therefore
almost pure sky, and their spread gives the noise even where the brighter half is full of stars.
Only finite samples above 0 count: 0 and less is the empty border of a registered image or clipped
black.

$$
w = 1.4826 \thinspace (m - d)
$$

Code: `engine/src/processes/sky_measure.cpp`, function `measure_sky`;
`engine/src/processes/arcsinh_stretch.cpp`, function `sky_black_point`.
Source: [S3] for measuring the noise on the darker half; the distance of the two medians as the
width is Starbench's derivation: from the normal distribution. The median $d$ of the darker half is
the lower quartile of all samples, which lies 0.6745 standard deviations below the median, and
$1 / 0.6745 = 1.4826$.

The stretches set their black point a number of noise widths below the sky:

$$
b = \begin{cases}
\max(u, m - h w) & w > 0 \cr
0 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/sky_measure.cpp`, function `sky_black_point`.
Source: [S3] for a black point a number of noise widths below the median and not below the darkest
sample. Not from it are: the noise width above, which is the standard deviation of the noise, and
counting only samples above 0.

The factor $h$ is **Shadow clipping** (`shadow_clipping`). Statistical Stretch measures the sky of
each channel or of the luminance, and Detail-Preserving Stretch that of the brightness of each
pixel. For its **Neutral background** (`neutral_background`), Detail-Preserving Stretch uses only
the median $m$ of each channel.

Arcsinh Stretch measures $m$ and $w$ in the same way but has its own rule for black. It takes the
lowest of the black points of the channels, and not less than 0. The black point of a channel with
$w = 0$ is 0 here too, so that $b$ is then 0:

$$
b = \max\left(0, \min_{\text{channels}} (m - h w)\right)
$$

Code: `engine/src/processes/arcsinh_stretch.cpp`, function `sky_black_point`.
Source: [S4] for finding the black point from the sky. Not from it are: measuring on the darker
half, which also works where the sky is a very narrow peak in the histogram, and taking the lowest
of the channels.

The result is rounded to the decimals of its **Black point** (`black_point`) and kept within the
range of that setting.

## Which one does what

| Way | Works well for | What to watch for |
|---|---|---|
| clipped median | an image with much sky, also with negative samples | a nebula over more than half of the area; then use a rectangle or a ceiling |
| in cells | a background with a gradient | cells wholly on a nebula have a level too; the surface has to leave them out |
| darker half | a linear image about to be stretched | needs samples above 0; on an image filled with nebula, the darker half is nebula too |

Masked Stretch uses none of the three for its level but the plain median of the samples between two
limits, **Floor** and **Ceiling**, in the rectangle if one is chosen.
[Auto Stretch](../processes/auto_stretch.md) and
[Display Stretch](../procedures/display_stretch.md) use the plain median and MAD of a channel,
without clipping. The background around a single star is measured in a ring; see
[Aperture photometry](aperture-photometry.md).

## Edge cases

- NaN and infinite samples are never measured.
- A channel without a finite sample up to the ceiling has no clipped median. What follows is up to
  the process: Neutral Background stops with a message if the channel has finite samples above the
  ceiling, and leaves a channel without any finite sample as it is. In a rectangle it stops in both
  cases.
- In a constant image the noise width is 0. The clipped median is then the constant. From the darker
  half the black point is 0.
- With an even number of samples the median is the mean of the two middle ones.
- A rectangle that does not lie inside the image is refused with a message.
- Without a finite sample above 0, the darker half gives no sky. Arcsinh Stretch then sets black
  to 0.

## Accuracy

All samples of the plane, the area or the cell are used, and the medians are exact, not read from a
histogram. The measurement runs on the CPU, also when a GPU device is chosen, and gives the same
result with any number of threads.

How far the level is from the true sky depends on the noise and on the number of samples. For 57000
sky samples with noise of 0.004 and stars on 4 percent of the pixels,
`tests/neutral_background_test.cpp` checks that Neutral Background brings the backgrounds of the
three channels within 1.5e-4 of their common level, for tolerances from 1 to 10.

For the darker half, `tests/arcsinh_stretch_test.cpp` checks the black point that Arcsinh Stretch
finds in made-up images of 1, 3 and 4 channels, with 150 stars on a sky of even, normally distributed
noise. With **Shadow clipping** at 1, 2.8 and 5 it lies within 0.3 noise widths of the lowest sky
level of the channels less that many noise widths. A gradient spreads the darker half, and what it
adds counts as noise; remove it before the stretch. `tests/arcsinh_stretch_test.cpp` holds the black
point found on an even gradient to the quartiles of gradient and noise together.

## Sources

- [S1] E. Bertin and S. Arnouts, "SExtractor: Software for source extraction", Astronomy and
  Astrophysics Supplement Series 117 (1996), 393-404, section on background estimation. Used for:
  the clipping around the median and the mesh of cells.
- [S2] P. J. Rousseeuw and C. Croux, "Alternatives to the Median Absolute Deviation", Journal of the
  American Statistical Association 88 (1993), 1273-1283, section 1. Used for: the noise width from
  the MAD.
- [S3] Franklin Marek, Statistical Stretch in Seti Astro Suite Pro (GPL-3.0),
  <https://github.com/setiastro/setiastrosuitepro>, read in version 2.2.3. Used for: the noise
  from the darker half, and the black point a number of noise widths below the median and not below
  the darkest sample. No code was taken.
- [S4] Riccardo Paterniti, VeraLux HyperMetric Stretch 1.5.2 (GPL-3.0-or-later),
  <https://gitlab.com/free-astro/siril-scripts>. Used for: the black point of Arcsinh Stretch from
  the sky. Written from the description of the method, not translated from the script.
