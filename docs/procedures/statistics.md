<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Statistics

Statistics shows numbers about the samples of an image: how bright it is, how much the samples vary,
how strong the noise is, and whether parts of it are clipped. It changes nothing in the image.

## When to use it

- You want to know the level of the sky background. In an image that is mostly sky, that is the median.
- You compare two stacks, or an image before and after a step, by their noise.
- You suspect that stars or the background are clipped. Then thousands of pixels share the highest or
  the lowest value.
- You look for the brightest or the darkest pixel.
- You need the brightness of the sky in magnitudes per square arcsecond, after
  [Flux Calibration](../processes/flux_calibration.md).

There is no signal-to-noise ratio among the numbers. From the samples of an image alone the signal is
not defined: the mean of a region holds the background, the sky glow and the target alike.

For the shape of the distribution, use the
[histogram panel](../user/preview-and-histogram.md#histogram-panel). For the values along a line, there
is the [line profile](line_profile.md).

## In the program

Process › Information › Statistics opens the window. It has a column for each channel and, for an image
of three channels, one for the luminance. The numbers follow every step and every undo.

They describe the image that a process would work on: all layers together, without the display stretch
and without the preview of a process window.

**Image** chooses the active image or one certain open image. When that one is closed, the window
follows the active image again and says so. **Region** measures the whole image or the pixels its
selection chooses. If no selection is switched on, the whole image is measured, and the line at the
bottom says so. **Range** leaves out samples at or below a low limit and at or above a high one.
With the limits 0 and 1 this leaves out the black edges of a registered stack and saturated stars.
It is off at first.

**Options** has three things to choose:

- which rows are shown,
- **Normalise Scale Estimators**, which is on at first. It turns three measures of the spread into
  estimates of the standard deviation, so that they can be compared with each other,
- the numbers: from 0 to 1, on the scale of 8, 10, 12, 14 or 16 bits, or in scientific notation. Very
  large values are always written in scientific notation.

**Copy** puts the table on the clipboard, and **Save as CSV...** writes it to a file, with lines before
it that name the image, the region and the options. The window keeps its options for the next time.
While it measures again, the old numbers stay, dimmed. The noise takes longest and appears last. A dash
means that there is no value.

### The rows

While **Normalise Scale Estimators** is on, three labels carry the factor:
"Average deviation × 1.2533", "MAD × 1.4826" and "√ Biweight midvariance ÷ 1.009179".

| Row | Meaning |
|---|---|
| Samples | how many samples the numbers are made of |
| Non-finite | samples without a value (NaN) or infinite; they are never measured |
| Out of range | finite samples that **Range** leaves out |
| Mean | arithmetic mean |
| Median | the middle value |
| Median, mag/arcsec² | surface brightness of the median in AB magnitudes. A dash in the column Luminance, without the zero points of Flux Calibration, and if the median is not above 0 |
| Minimum, Maximum | lowest and highest value |
| Minimum at x, y; Maximum at x, y | first pixel with that value, row by row from the top left; columns and rows count from 0 |
| Pixels at the minimum; Pixels at the maximum | how many samples have that value |
| Standard deviation | spread about the mean |
| Average deviation | mean distance from the median |
| MAD | median distance from the median; stars hardly change it |
| Biweight midvariance | a variance in which outliers count less or not at all |
| Variance | the square of the standard deviation |
| Noise (multiscale, 1 layer) | noise from pixel to pixel, without stars and nebulae |

One pixel at the maximum is usually a hot pixel or the core of a star. Thousands often mean a
clipped image. The surface brightness is that of the sky only as long as the background has not been
taken off.

## Method

1. The samples that count are chosen: by the region, by the selection and by the range. A selection
   only chooses pixels. A pixel counts if its weight is above 0, or below 1 if the selection is
   inverted. The weight does not make it count more or less.
2. Counts, lowest and highest value, mean, variance and standard deviation are taken block by block,
   and the blocks are joined.
3. The median and the measures about it are taken from all samples that count. Nothing is estimated
   from a part of the samples or from a histogram.
4. The noise is measured on the differences between neighbouring pixels, where no star or nebula
   shows.
5. The luminance is computed for each pixel first and then measured like a channel.

## Mathematics

| Symbol | Meaning |
|---|---|
| $x_i$ | the samples that count, $i = 1 \dots n$ |
| $n$ | their number, the row Samples |
| $\bar{x}$ | mean |
| $V$ | variance |
| $\sigma$ | standard deviation |
| $a$, $b$ | two parts of the samples, with $n_a$, $n_b$ samples and the means $\bar{x}_a$, $\bar{x}_b$ |
| $S$, $S_a$, $S_b$ | sum of the squared distances from the mean: of all samples, and of each part |
| $d$ | difference of the means, $\bar{x}_b - \bar{x}_a$ |
| $B$ | bits of the number format: 8, 10, 12, 14 or 16 |

### Mean, variance and standard deviation

$$
\bar{x} = \frac{1}{n} \sum_{i=1}^{n} x_i, \qquad
V = \frac{1}{n} \sum_{i=1}^{n} (x_i - \bar{x})^2, \qquad
\sigma = \sqrt{V}
$$

Code: `engine/src/statistics.cpp`, functions `block_moments`, `channel_moments` and `span_statistics`.
Starbench's choice: the sum is divided by $n$ and not by $n - 1$, so $V$ is the variance of these samples
themselves; the code gives no reason.

The samples are taken in blocks of 65536. Each block takes its mean first and the squared distances
in a second pass, which avoids rounding errors. The blocks are joined in their order:

$$
\bar{x} = \bar{x}_a + d \thinspace \frac{n_b}{n}, \qquad
S = S_a + S_b + d^2 \thinspace \frac{n_a n_b}{n}
$$

Code: `engine/src/statistics.cpp`, function `add_moments`.
Source: [S1].

Here $n = n_a + n_b$, and in the end $V = S/n$. Joining in a fixed order gives the same
result for any number of threads.

### The measures about the median

Their formulas and sources are on the page [Robust statistics](../methods/robust-statistics.md):

| Row | As measured | With Normalise Scale Estimators |
|---|---|---|
| Median | [mean of the two middle values](../methods/robust-statistics.md#median-the-mean-of-the-two-middle-values) if $n$ is even | the same |
| MAD | [median absolute deviation](../methods/robust-statistics.md#median-absolute-deviation) | times 1.4826 |
| Average deviation | [mean distance from the median](../methods/robust-statistics.md#average-deviation) | times $\sqrt{\pi/2} = 1.2533$ |
| Biweight midvariance | [a variance](../methods/robust-statistics.md#biweight-midvariance) | its root, divided by 1.009179 |

The normalised numbers estimate the standard deviation of normally distributed samples. For pure noise
they nearly agree. Where stars or nebulae fill part of the image, the standard deviation is larger than the
others.

### Noise, luminance and surface brightness

The noise is estimated
[from the multiresolution support](../methods/noise-estimation.md#from-the-multiresolution-support). It
takes the noise to be independent from pixel to pixel, so it reads too low after an interpolation such as
in Star Alignment.

The luminance is $0.2126 R + 0.7152 G + 0.0722 B$ as on the page
[Colour spaces](../methods/colour-spaces.md#luminance). It is meant for linear images. The surface
brightness is explained under
[The brightness of the sky](../methods/flux-scale.md#the-brightness-of-the-sky).

### Numbers on the scale of a camera

In the formats of 8 to 16 bits a value is multiplied by $2^B - 1$, and a variance by $(2^B - 1)^2$.

Code: `app/src/statistics_window.cpp`, function `statistics_value_text`.
Starbench's derivation: an image from 0 to 1 is spread over the whole numbers from 0 to $2^B - 1$, and a
variance grows with the square of that factor.

## Edge cases, NaN and colour

- Samples without a value (NaN) and infinite samples are counted and otherwise ignored. For the
  luminance, a pixel with NaN in one channel has no value.
- If no sample is left, the numbers are NaN; the window shows a dash.
- If all samples are equal, every measure of the spread is 0.
- The biweight midvariance is 0 if the MAD is 0.
- The noise is 0 if the samples show none or no usable detail is left.
- −0 and 0 count as the same value.
- An image with another number of channels than three has no luminance.
- The low limit of the range must be below the high one.
- The numbers are the same, bit for bit, for any number of threads (`tests/statistics_test.cpp`,
  `tests/statistics_options_test.cpp`).

There is no GPU version; the CPU does the work.

## From the command line and Python

```sh
starbench-cli stats input.xisf
starbench-cli stats input.xisf --with noise,extreme_counts --range 0,1 --luminance
```

`stats` shows the counts, the lowest and highest value, mean, standard deviation, median and MAD of each
channel. `--with` adds others, or `all`. `--region` measures a rectangle. The surface brightness is
shown only in the window.

```python
import starbench
image = starbench.load_image("input.xisf")
for channel in starbench.image_statistics(image, noise=True, range=(0, 1)):
    print(channel.median, channel.mad, channel.noise)
luminance = starbench.luminance_statistics(image)
```

In Python, `region` measures a rectangle, and `mask` takes an image of weights that chooses pixels. The
command line, Python and the tool `image_statistics` for assistants give the MAD, the average deviation
and the biweight midvariance as measured, without a factor. The tool also gives the MAD times 1.4826 as
`noise_sigma`.

## Sources

- [S1] T. F. Chan, G. H. Golub and R. J. LeVeque, "Algorithms for computing the sample variance: analysis
  and recommendations", The American Statistician 37 (1983), 242-247. Used for: joining the means and the
  squared distances of two parts.

The sources of the other measures are named on the pages linked above.

## See also

- [Robust statistics](../methods/robust-statistics.md) and
  [Noise estimation](../methods/noise-estimation.md): the formulas
- [Preview and histogram](../user/preview-and-histogram.md): the distribution as a picture
- [Star Measurement and Aberration Inspector](star_measurement.md): numbers about the stars
- [Flux Calibration](../processes/flux_calibration.md): needed for magnitudes
