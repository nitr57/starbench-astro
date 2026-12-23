<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Line Pattern Removal

`line_pattern_removal` · Menu: Preprocessing · Linear data: yes · GPU: CPU only

Line Pattern Removal takes horizontal and vertical stripes out of an image. It measures how far each
row and column of the sensor lies above or below the sky beside it and subtracts the difference.
Stars, nebulae, galaxies and the gradient of the sky stay.

## When to use it

- The image shows fine stripes along the rows or columns (banding), most visibly in short or
  narrowband exposures and in the stack of many of them.
- One column or row is brighter or darker than its neighbours from some pixel on.
- The best place for it is the single frame before registration. There the lines still lie on the
  rows and columns of the image, and the pattern, which changes from frame to frame, is not yet
  mixed. For the files of a whole night, switch on **Remove line pattern** in [Cosmetic
  Correction](../procedures/cosmetic_correction.md); this process does the same for one open image.
- On a stack it removes what the frames had in common, as long as they were not rotated against each
  other.
- Lines that are dead, saturated or react differently to light are defects, a matter for Cosmetic
  Correction. A brightness that differs from line to line by a factor is a matter for the flat
  field.

## In the program

The window has no editor of its own; every setting is a row of the form. **Step limit** counts only
while **Partly defective lines** is on.

The preview always computes the whole image at full size: a reduced copy would average the lines
away. After a run, a message says how strong the pattern was, for example "rows 0.82 noise widths,
columns not found, 1 partial line".

**Line pattern** in the window chooses what becomes of the pattern that was found: not kept, a
separate image, or a layer above the image with the blend mode Subtract. It can be chosen while
**Result** is the corrected image and the process acts on the pixels of a layer. The process can
also be an adjustment layer.

## Parameters

<!-- BEGIN GENERATED PARAMETERS line_pattern_removal -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Lines | `lines` | | one of `both`, `rows`, `columns` | `both` | | Which lines carry the pattern: rows, columns, or both (the default). Lines of a direction that show no pattern are left as they are, so both is safe.<br>`both` (Rows and columns): Rows first, then columns.<br>`rows` (Rows): Horizontal lines only.<br>`columns` (Columns): Vertical lines only. |
| Partly defective lines | `partial` | | `true` or `false` | `true` | | Also finds lines whose offset changes part way along them, such as a column that sits higher from one row downwards, and corrects each part on its own. |
| Result | `result` | | one of `corrected`, `pattern` | `corrected` | | The corrected image (the default), or the line pattern that is subtracted from it, to see what goes.<br>`corrected` (Corrected image): The image with the line pattern subtracted.<br>`pattern` (Line pattern): The offsets that are subtracted, in place of the image. Laid above the image as a layer with the blend mode Subtract it gives the corrected image exactly. |
| Pieces along a line | `pieces` | Fine tuning | whole number from 1 to 16 | `1` | | How many pieces each line is measured in. 1 (the default) gives each line one offset; more follow an offset that changes gradually along the line, each piece measured with more noise. |
| Step limit | `partial_limit` | Fine tuning | real number from 4 to 50 sigma | `8` sigma | `partial` is `true` | How certain a change of a line's offset part way must be to be corrected: its size over its uncertainty. Lower finds weaker changes and risks taking the noise for one. Only with Partly defective lines. |
| Object limit | `protection` | Fine tuning | real number from 1.5 to 10 sigma | `3` sigma | | Areas brighter than the smoothed background by more than this many noise widths, or darker by more than twice as many, are left out of the measurement of their lines: stars, nebulae, galaxies and dark clouds. Lower protects fainter objects and measures each line on fewer pixels. |
| Background scale | `background_scale` | Fine tuning | real number from 16 to 1024 px | `64` px | | The size of the cells of the background surface, in pixels; each line is also compared with the lines within a quarter of this on each side. A pattern that changes over fewer lines than about half of this is removed, broader shading stays as background. |
| Each colour on its own | `per_colour` | Fine tuning | `true` or `false` | `true` | | In a raw colour frame whose header names its Bayer pattern, each colour of the pattern is measured and corrected as an image of its own. Off measures the frame as one image. |

<!-- END GENERATED PARAMETERS line_pattern_removal -->

**Background scale** decides how broad a stripe can be: a pattern that changes over fewer lines than
about half of it is removed, broader shading stays as sky. Raise it for broader stripes.

**Pieces along a line** is for an offset that slowly grows or fades along the line, as strong
vignetting leaves it after the flat field. **Partly defective lines** is for a sudden jump.

## Method

Each channel is treated as an image of its own. A raw colour frame whose header names its Bayer
pattern is taken apart into the four places of the pattern, unless **Each colour on its own** is
off. The colours have different levels, and the flat field has scaled the offsets of each by another
factor.

1. The sky is measured in cells and a smooth surface laid through them. It is taken off for the
   measurement.

   Code: `engine/src/frames/line_pattern.cpp`, function `subtract_background`.

2. For each row, the mean of what is left is taken along the row, less the rows beside it. That is
   its offset. The columns follow in the same way, with the offsets of the rows taken off.

   Code: `engine/src/frames/line_pattern.cpp`, functions `measure_lines` and `measure_piece`.

3. Stars, nebulae and galaxies are found and left out, and everything is measured again, four times
   in all. A bright object therefore does not darken the lines that run through it.

   Code: `engine/src/frames/line_pattern.cpp`, functions `build_mask` and `run`.

4. If the rows or the columns show no more pattern than the noise of the measurement, their offsets
   are dropped.

   Code: `engine/src/frames/line_pattern.cpp`, function `significant`.

5. With **Partly defective lines**, each line is searched for places where its offset jumps, and
   every part between them gets an offset of its own.

   Code: `engine/src/frames/line_pattern.cpp`, functions `find_parts` and `split`.

6. The offsets are subtracted.

   Code: `engine/src/frames/line_pattern.cpp`, function `remove_line_pattern`.

## Mathematics

The formulas are written for the rows. For the columns, rows and columns change places. The
parameter `lines` chooses the directions that are measured; the offsets of the other one are 0.

| Symbol | Meaning |
|---|---|
| $I$, $I'$ | a sample before and after the process |
| $i$ | number of the line |
| $t$ | place along the line, in pixels |
| $O$ | light of the stars, nebulae and galaxies |
| $B$ | background: the smooth surface of the sky |
| $R$ | what the background leaves |
| $o_i(t)$ | offset of line $i$ at the place $t$ |
| $p_t(i)$ | offset of the crossing line $t$ at the same pixel |
| $E$ | what the background and all offsets found so far leave |
| $G_i(t)$ | reference: mean of $E$ in the lines beside line $i$ |
| $h$ | number of lines on each side that form the reference |
| $a$ | the parameter `background_scale`, in pixels; halved for a place of the Bayer pattern |
| $\sigma$ | noise of one sample |
| $n$ | number of samples a line is measured on |
| $k$ | the parameter `protection` |
| $N$ | number of lines measured in one direction |
| $d_i$ | difference between the two halves of line $i$ |
| $Q_i(t)$ | what line $i$ has above the lines next to it |
| $\sigma_Q$ | noise of $Q$ |
| $J$ | size of a jump over its uncertainty |

### The model

$$
I = O + B + o_i(t) + p_t(i) + \text{noise}
$$

$$
I' = I - \left(o_i(t) + p_t(i)\right)
$$

Code: `engine/src/frames/line_pattern.cpp`, functions `pattern` and `remove_line_pattern`.
Source: [S1] for an offset per row that is added at the read-out and corrected by subtracting it;
the same for columns is Starbench's choice: the code gives no reason.

### The background

The surface runs through the levels of cells of about $a$ pixels, with at least two along the longer
side. Each level is a clipped median; see [Sky
background](../methods/sky-background.md#in-the-cells-of-a-grid). Between the centres of the cells
the surface is interpolated linearly in both directions, and it is continued in a straight line
beyond the outer ones.

A cell on a large object must not lift the surface. For each cell the median of the cells within two
of it is taken off its level. A cell is left out if this difference lies above the median of all
differences by more than $k$ times their scatter, or below it by more than $2 k$ times. With fewer
than 8 differences no cell is left out. From the second round on, the cells are measured without the
masked pixels and with the offsets found so far taken off, and a cell more than half masked is left
out too. Cells without a level take the mean of their neighbours.

### The offset of a line

$$
R = I - B, \qquad E = R - o_i(t) - p_t(i)
$$

$$
o_i = \operatorname{mean}_t \left(R - p_t(i) - G_i(t)\right), \qquad
G_i(t) = \operatorname{mean}_{0 < \lvert l - i \rvert \le h} E_l(t), \qquad
h = \max\left(4, \operatorname{round}(a / 4)\right)
$$

Code: `engine/src/frames/line_pattern.cpp`, functions `residual`, `line_samples`, `level`,
`measure_lines` and `measure_piece`.
Starbench's choice: the reference takes out what the surface left of the sky. A line that runs
beside a galaxy for most of its length shares that error with the lines beside it.

$E_l(t)$ is $E$ in line $l$ at the place $t$. Only pixels outside the objects count. At the border
of the image more lines of the reference are taken from the inner side. In an image of few lines $h$
is at most half of the other lines. The mean over $t$ is clipped: samples more than $3 \sigma$ from
the median are left out, then those more than $3 \sigma$ from the mean of the rest. $\sigma$ is
1.4826 times the
[median absolute deviation](../methods/robust-statistics.md#median-absolute-deviation) of $E$
outside the objects, in a large image over a regular sample of the pixels. If that deviation is 0,
as in coarsely quantised data, $\sigma$ is 1.2533 times the mean absolute deviation from the median.
A line of which fewer than a tenth of the samples, or fewer than 8, are left is not measured and
gets no offset. Each time a direction is measured, the mean of its offsets is taken off them, so
that the brightness of the image stays.

A mean of $n$ samples has noise too, and it is subtracted with the offset:

$$
\sigma_o = \frac{\sigma}{\sqrt{n}}
$$

Code: `engine/src/frames/line_pattern.cpp`, function `measure_piece`.
Starbench's derivation: the noise of the mean of $n$ independent samples; for a line of 1000 samples
it is 3 % of the noise of the image.

With `pieces` above 1 the line is cut into that many equal pieces and each is measured so. Between
the middles of the pieces the offset runs in a straight line; before the first middle and after the
last it is constant. A piece that could not be measured is passed over: the line runs between the
measured pieces beside it.

### Leaving out objects

The first round measures everything. Before each later round $E$ is smoothed: by a median of three
across the columns, one across the rows, and a mean over 7 x 7 pixels. The two medians take out
single defective lines, so that such a line is not taken for an object. Pixels at which the smoothed
value $\bar{E}$ stands out are masked, along with those within 3 pixels of them:

$$
\bar{E} > \operatorname{median}(\bar{E}) + k \thinspace \sigma_{\bar{E}} \qquad \text{or} \qquad
\bar{E} < \operatorname{median}(\bar{E}) - 2 k \thinspace \sigma_{\bar{E}}
$$

Code: `engine/src/frames/line_pattern.cpp`, function `build_mask`.
Starbench's choice: the code gives no reason for the wider limit below.

$\sigma_{\bar{E}}$ is the noise width of all smoothed values, those on objects included, and is
found like $\sigma$. The offsets of the first round were measured with the objects; they serve for
the first mask and for the background measured with it, and are then set to 0.

### Is there a pattern at all?

The two halves of a line have the same offset but different noise. Their difference shows how
uncertain the measurement is. The offsets of a direction are kept only if

$$
\sum_i o_i^2 > \left(1 + \frac{10}{\sqrt{N}}\right) \sum_i \frac{(d_i - \tilde{d})^2}{4}
$$

Code: `engine/src/frames/line_pattern.cpp`, function `significant`.
Starbench's derivation: $o_i$ has the variance $\sigma^2 / n$ and $d_i$ has $4 \sigma^2 / n$, so
without a pattern the ratio of the two sums is about 1 and scatters by $2 / \sqrt{N}$; the limit
allows five times that.

$\tilde{d}$ is the middle one of the sorted $d_i$. Where one half of a line has no samples left,
because a large object or an area without values covers it, the samples of the other half are halved
instead. With `pieces` above 1, each piece counts as a line. Partly defective lines
are looked for in any case.

### Partly defective lines

$Q_i(t)$ is $E$ in line $i$ less the median of $E$ in the two lines on either side of it. The sky,
which neighbouring lines share, and the offsets of whole lines drop out. If the offset jumps at some
place, the mean of $Q$ before it differs from the mean after it:

$$
J = \frac{\lvert \bar{Q}_1 - \bar{Q}_2 \rvert}{\sigma_Q \sqrt{1/n_1 + 1/n_2}}
$$

Code: `engine/src/frames/line_pattern.cpp`, function `split`.
Source: [S3] for the statistic of one change of the mean; [S2] for cutting the parts again.

$\bar{Q}_1$ and $\bar{Q}_2$ are the means of the $n_1$ samples before and the $n_2$ after the place.
The line is cut where $J$ is largest, if it exceeds `partial_limit` there. Each part is searched
once more, so a line has at most four parts. A part has at least 16 samples. Samples with
$\lvert Q \rvert$ above $5 \sigma_Q$ are left out. The mean of $Q$ in each part is added to the
offset of the line there.

## Edge cases, NaN and colour

- NaN and infinite samples are not measured and stay as they are.
- With **Line pattern** as the result, the output holds the offsets also at such samples, and 0 in a
  channel in which no pattern is found.
- Values outside 0 to 1: nothing is clipped or scaled, so the image stays linear. Samples can fall
  below 0.
- Colour: every channel has a pattern of its own. A channel in which no pattern is found keeps its
  bits, on the CPU.
- Alpha and further channels: they are measured and corrected like colour channels.
- Raw colour frames: the four places are measured apart only in an image of one channel whose header
  names a Bayer pattern of 2 x 2 cells. If the header names another colour filter array, the image
  is measured as a whole, with a warning.
- Selection and mask: the measurement uses the whole image. A selection mixes the result with the
  old image by its weight.
- An object that fills nearly a whole line leaves too few samples to measure it. Its offset is then
  0.
- No noise, or a side of fewer than 4 pixels: the channel stays as it is.
- Flux calibration: the process keeps the scale of the samples, so the keywords of [Flux
  Calibration](flux_calibration.md) stay in the header.

### Accuracy

`tests/line_pattern_removal_test.cpp` lays offsets over a made-up sky with a gradient, 150 stars, a
galaxy and a faint nebula. With the default settings it checks these bounds, the first three with
random offsets of 0.8 noise widths and a wave of 0.5 in the rows, random ones of 0.4 in the columns
and two lines that jump:

- of the pattern narrower than 16 lines less than 0.07 noise widths are left in the rows and less than
  0.08 in the columns, about the noise of the median of one line;
- less than 0.2 noise widths are left of the rows in all, since the broad part of random offsets
  stays;
- each part of the two lines that jump ends within 0.25 noise widths of its neighbours;
- the rows beside the galaxy are darkened by less than 0.05 noise widths, where subtracting the
  median of each row darkens them by more than 1;
- the gradient stays: away from the galaxy, the mean of no block of 60 x 60 pixels moves by more
  than 0.15 noise widths;
- an image without a pattern stays as it is, bit for bit on the CPU;
- the result does not depend on the number of threads.

The pattern of Result Line pattern, laid above the image with the blend mode Subtract, gives the
corrected image bit for bit on the CPU.

## GPU

<!-- BEGIN GENERATED GPU line_pattern_removal -->

The process runs on the CPU only.

<!-- END GENERATED GPU line_pattern_removal -->

There is one computation, on the CPU, whichever device is chosen; see [GPU
exactness](../methods/gpu-exactness.md).

## From the command line and Python

- `starbench-cli apply line_pattern_removal input.xisf output.xisf --lines rows`; see [Command
  line](../cli.md).
- `starbench.line_pattern_removal(image, lines="rows")`; see [Python](../python.md). The image is
  changed in place.

For frame files, `starbench-cli cosmetic-correction` has the option `--line-pattern`.

## Sources

- [S1] L. Shao, H. Zhan, C. Liu, H. Chi, Q. Luo, H. Mu and W. Shi, "The Impact of Bias Row Noise to
  Photometric Accuracy: Case Study Based on a Scientific CMOS Detector", Research in Astronomy and
  Astrophysics 24 (2024), 025021, doi:10.1088/1674-4527/ad1793. Used for: offsets of the rows that
  are subtracted.
- [S2] A. J. Scott and M. Knott, "A cluster analysis method for grouping means in the analysis of
  variance", Biometrics 30 (1974), 507-512. Used for: cutting a line in two again and again.
- [S3] D. V. Hinkley, "Inference about the change-point in a sequence of random variables",
  Biometrika 57 (1970), 1-17. Used for: the test for a change of the mean.

**Sources.** L. Shao et al., Research in
Astronomy and Astrophysics 24 (2024), 025021, doi:10.1088/1674-4527/ad1793 (row offsets of CMOS
sensors as an additive read-out offset); B. J. Rauscher, PASP 136 (2024), 015001 (NSClean); A. J. Scott
and M. Knott, Biometrics 30 (1974), 507-512; D. V. Hinkley, Biometrika 57 (1970), 1-17.

## See also

- [Cosmetic Correction](../procedures/cosmetic_correction.md), the same for frame files, and for
  defective pixels and lines
- [Gradient Removal](gradient_removal.md), for broad unevenness of the sky
- [Sky background](../methods/sky-background.md), how the cells are measured
- [Robust statistics](../methods/robust-statistics.md), medians and noise widths
