<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Value ranges

Used by: [Opening and saving](../user/opening-and-saving.md), [Pixel Math](../processes/pixel_math.md),
[External tools](../user/external-tools.md), [Calibration](../procedures/calibration.md),
[Processes](../processes/README.md)

Starbench keeps the samples of an image as 32-bit floating-point numbers, with 0 for black and 1 for
white. Samples below 0 and above 1 are allowed and stay as they are, unless a step cannot take them.

This page says where samples outside 0 to 1 are kept, where they are limited, and what Starbench tells
you when that happens. All parts of the program share these rules.

## Symbols

| Symbol | Meaning |
|---|---|
| $v$ | a sample as a floating-point number |
| $N$ | the largest number the integer samples of a file hold: 255 for 8 bits, 65535 for 16 bits, $2^{32} - 1$ for 32 bits; for signed integers that of the unsigned type of the same width |
| $q$ | a stored integer sample |
| $z$, $k$ | zero point and scale that a FITS file gives for its integers (`BZERO`, `BSCALE`) |
| $n$ | number of finite samples |
| $n_1$ | number of finite samples above 1 |
| $m$ | highest finite sample |
| $c$ | factor for scaling an image down before a step and up after it |

## Samples outside 0 to 1

Such samples have a meaning. In a calibrated image the sky can lie around 0, and half of its noise is
then negative. In an image put together from several exposures, or after sharpening, the cores of
bright stars can lie above 1. Cutting them off would shift the mean of the sky and flatten the stars.

- **Kept.** Files of floating-point samples hold any value. Many processes, such as
  [Wavelet Noise Reduction](../processes/wavelet_noise_reduction.md) and
  [Multiscale Detail](../processes/multiscale_detail.md), compute with the samples as they are and do
  not limit the result.
- **Limited by a stretch.** The stretches define black and white, so many of them end at 0 and 1. The
  page of each process says what it does.
- **Shown as 0 or 1.** The screen shows a sample below 0 as black and one above 1 as white. The image
  is not changed by that.
- **Limited when stored as integers** and **limited for some external tools**, as described below.

## Rounding to a 32-bit float

Processes compute in 64-bit numbers and round the result to 32 bits. A result can be too large for
that, for instance after a division by a very small number. With $F$ for the largest 32-bit float,
about $3.4 \cdot 10^{38}$:

$$
\text{result} = \begin{cases}
\text{the nearest 32-bit float} & \lvert v \rvert \le F \cr
\pm F & F < \lvert v \rvert < 2^{128} - 2^{103} \cr
\pm \infty & \lvert v \rvert \ge 2^{128} - 2^{103}
\end{cases}
$$

Code: `engine/src/process/float_result.h`, function `float_result`.
Source: [S1].

The sign is that of $v$, and NaN, the mark for a sample without a value, stays NaN. The upper limit is
the middle between $F = 2^{128} - 2^{104}$ and $2^{128}$: from there on, rounding to the nearest number
leads out of the range of a float.

## Storing as integers

Files with integer samples hold 0 to 1 only: FITS, XISF and TIFF with integer samples, and every PNG
and JPEG file.

$$
q = \begin{cases}
0 & v \le 0 \text{ or } v \text{ is NaN} \cr
\lfloor v N + 1/2 \rfloor & 0 < v < 1 \cr
N & v \ge 1
\end{cases}
$$

Code: `engine/src/io/sample_conversion.h`, function `quantize`.
Starbench's choice: the two ends of the range become the smallest and the largest integer, and the
numbers between are rounded to the nearest.

Reading turns the integer back:

$$
v = \frac{q}{N}
$$

Code: `engine/src/io/sample_conversion.h`, function `normalize`.
Starbench's derivation: from the formula before, without its rounding.

Integers that a FITS file stores with a zero point and a scale are converted with them first, and then
divided by the full range of the type the file stores:

$$
v = \frac{z + k \thinspace q}{N}
$$

Code: `engine/src/io/fits_format.cpp`, function `convert_integers`.
Source: [S2] for $z + kq$; the division by $N$ is Starbench's choice: it leads to 0 to 1.

Signed integers can therefore give negative samples, down to about -0.5. Integers that the file marks
as undefined (`BLANK`) become NaN. Floating-point samples are taken as stored; in a FITS file its zero
point and scale are applied to them.

To keep samples outside 0 to 1, save with floating-point samples. An
[export](../formats/export.md) as PNG or JPEG can apply the display stretch before it rounds.

## Images in data numbers

The samples of a floating-point file can be counts from 0 to 65535 instead of numbers from 0 to 1. A
stretch would turn such an image white. An image counts as one in data numbers if more than half of
its finite samples lie above 1:

$$
2 \thinspace n_1 > n
$$

Code: `engine/include/starbench/data_numbers.h`, function `data_numbers_by_count`.
Starbench's choice: the majority of the samples decides, so a few bright stars or a hot pixel above 1 do
not make an image one in data numbers.

When such a file is opened, every sample is divided by 65535:

$$
v_{\text{new}} = v \cdot \frac{1}{65535}
$$

Code: `engine/src/data_numbers.cpp`, function `scale_data_numbers`.
Source: [S3].

The factor is fixed, so 0 stays 0 and the proportions of the samples stay. Samples above 65535 stay
above 1, and negative ones stay negative. The keywords `DATAMIN` and `DATAMAX` are divided too, and a
`HISTORY` keyword records the step. The program says so in its console, the command line on its error
stream and Python in a warning. To keep the samples as stored, switch off
**Scale data numbers in floating-point files to 0 to 1** in the settings, or give `--as-stored` on the
command line or `as_stored=True` in Python.

If an image is kept in data numbers, the processes that need 0 to 1 refuse it with a message, as
soon as one channel meets the rule. These are Curves, Convert to sRGB, Dynamic Range Compression,
Adaptive Histogram Equalisation, Colour Ranges, Dark Structure Enhancement, Faint Stars and every stretch
except Auto Stretch, which has a check of its own: it refuses an image whose sky lies at 1 or above. An adjustment layer skips the rule, because
the layers below it can bring a picture above 1. Where the sky of such a picture lies at 1 or above,
Auto Stretch, Balanced Stretch, Statistical Stretch and Detail-Preserving Stretch leave it as it is
and say so. An export without the display stretch divides an image in data numbers by 65535 as opening
does.

## Limits of external tools

Some external tools take samples from 0 to 1 only. Their bridges write a limited copy for the tool:

$$
v_{\text{tool}} = \begin{cases}
\min(\max(v, 0), 1) & v \text{ is a number} \cr
0 & v \text{ is NaN}
\end{cases}
$$

Code: `engine/src/external/exchange.cpp`, function `write_exchange_input`.
Starbench's choice: the tool gets samples it can work with, and what was limited is reported.

Your image itself is not limited, but the result is the tool's own, and it does not hold what lay
outside. Other bridges hand every sample over as it is.

If the bright cores matter, scale the image down before the step and back up after it, for example
with [Pixel Math](../processes/pixel_math.md): `v / c` before and `v * c` after. The message names a
factor that is large enough:

$$
c = \max(1, \lceil m \rceil)
$$

Code: `engine/src/process/sample_range.cpp`, function `sample_range_scale`.
Starbench's choice: a whole number is easy to write and to undo.

## What Starbench reports

Three steps count samples outside 0 to 1 and tell you once they are done:

| Step | What is counted |
|---|---|
| A bridge that limits | the samples it changed for the tool |
| Saving or exporting with integer samples | the samples the integers limited; the file is written all the same |
| Pixel Math | the samples outside 0 to 1 the expression gave, over the whole image, before a selection or a mask takes effect |

The message gives four counts: finite samples above 1 with the highest, finite samples below 0 with the
lowest, infinite samples, and samples without a value. Pixel Math counts an infinite sample or one
without a value only where the samples that the expression names at this pixel were finite. So it
reports what the expression made, such as a division by 0, and not what was there before. If nothing
lay outside, there is no message.

The window of the process or the console shows the message, the command line writes it as a warning,
and Python raises a `UserWarning`. The MCP server returns the counts as `sample_range`.

## Edge cases

- **Infinite samples** become 1 or 0 by their sign, both in integer files and for a tool that is
  limited to 0 to 1.
- **A sample of exactly 0 or 1** is inside the range and is not counted.
- **An image without a finite sample** is not one in data numbers.
- **Unsigned integers in the TIFF variant that stores white as 0** are turned round before they are
  divided.

## Accuracy

Storing as integers changes a sample from 0 to 1 by at most half a step, $1/(2N)$: about 0.002 with
8 bits and 0.0000076 with 16 bits. All formats use the same conversion. JPEG compresses afterwards with
loss, so its samples can differ by more. The conversion and the counting run on the CPU.

`tests/saved_sample_range_test.cpp` checks the counts, the message and the stored samples for FITS, XISF
and TIFF with 8, 16 and 32 bits, and for exports. `tests/data_numbers_test.cpp` checks the rule of data
numbers and the refusal, and `tests/external_bridge_test.cpp` the limiting for external tools.

## Sources

- [S1] IEEE 754-2019, the standard for floating-point arithmetic, clause 4.3.1. Used for: the
  rounding to a 32-bit float.
- [S2] FITS Standard, version 4.0 (IAU FITS Working Group, 2018 July 22), section 4.4.2.5, equation
  3. Used for: zero point and scale of integers.
- [S3] Siril (GPL-3.0-or-later), <https://gitlab.com/free-astro/siril>,
  `src/io/image_format_fits.c`. Used for: the fixed factor 65535, which is the same as in that
  program.
