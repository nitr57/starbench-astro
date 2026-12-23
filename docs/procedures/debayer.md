<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Debayer

`debayer` · Menu: Preprocessing · Command: `starbench-cli debayer` · GPU: CPU only

A colour camera has a filter in front of every pixel, so each pixel of its raw frame has seen only
red, green or blue. Debayer finds the two missing colours of every pixel from its neighbours and makes
a colour image of each frame.

## When to use it

- You have raw frames of a one-shot colour camera and want colour images of them. Use it after
  [Calibration](calibration.md) and [Cosmetic Correction](cosmetic_correction.md), which need the raw
  pixels, and before [Star Alignment](star_alignment.md).
- Not for the frames of a monochrome camera, whose pixels all see the same colour, nor for images that
  are in colour already.
- Not for cameras with an X-Trans filter. Debayer knows the four Bayer patterns only.
- [Preprocessing](preprocess.md) debayers the lights of a colour camera on its own.

Which method to choose:

- **RCD**, the default, suits most frames. It keeps stars sharp and nearly free of false colour.
- **VNG** also follows edges, but shows more false colour at stars and changes the colour of
  coloured stars more.
- **Bilinear** keeps the brightness of stars best in each colour. It is soft and shows the most false
  colour at stars.
- **Superpixel** interpolates nothing and gives an image of half the width and height. It suits
  frames whose stars are spread over many pixels, or a quick look.

## In the program

Process › Preprocessing › Debayer opens a window for a list of frames. Add Files..., Add Folder... or
dropping files on the window fill the list. The options stand in the sections Debayering and Output,
and with them the field Suffix. Under them are the output folder and two buttons:

- **Debayer** writes the results of all frames in the list into the output folder. Each row of the
  list then shows its status, its results and details such as the pattern and the noise.
- **Apply to Active Image** debayers the active image and opens the result as a new, unsaved image.
  The active image stays as it is. This always makes one colour image, whatever Write says.

The window keeps its options for the next time. Keep as Icon stores them with the frames and the output
folder on the workspace.

## Frames and files

**Frames.** A frame has one channel and at least 2 × 2 pixels. Its Bayer pattern is known from its
header or given by you. A frame that does not fit fails with a message, and the others go on unless
`stop_on_error` is set.

**Results.** Each result is named after its frame with the suffix `_debayered`: `input.xisf` gives
`input_debayered.xisf`. The parameter `output` chooses what is written:

| `output` | Files |
|---|---|
| `colour` | `input_debayered.xisf` |
| `channels` | `input_debayered_R.xisf`, `input_debayered_G.xisf`, `input_debayered_B.xisf` |
| `both` | all four |

The run is refused before any frame is read if a result would replace one of the frames or if two
frames would give the same file. A result is written under a temporary name and renamed when it is
complete, so a run that is cancelled leaves no partial file. If one of several files of a frame cannot
be written, the frame fails and the files written before stay.

**Header.** The result keeps the header of the frame, with these changes:

- BAYERPAT, XBAYROFF and YBAYROFF are removed, and so are older noise and PSF signal keywords.
- With `measure_noise` the noise of red, green and blue is written as NOISE00, NOISE01 and NOISE02, and
  the PSF signal of the colour image as the keywords PSFFLX, PSFMFL, PSFMST, PSFNST and PSFSGN with the
  number of the channel, and PSFSGTYP for the profile that was fitted; see
  [Frame weights](../methods/frame-weights.md).
- A file of a single channel has the noise and the PSF signal of this channel, with the number 00.
- A weight that was stored for the frame is stored for each of the three channels.
- HISTORY names the method, the pattern and where the pattern came from.
- With `superpixel` the pixel sizes XPIXSZ, YPIXSZ, PIXSIZE1 and PIXSIZE2 and the pixel scales PIXSCALE and
  SCALE are doubled. An astrometric solution is removed with a warning, because it does not fit the new
  pixels.

## Parameters

<!-- BEGIN GENERATED PARAMETERS debayer -->

`starbench-cli preprocess --set debayer.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Method | `method` | Debayering | one of `rcd`, `vng`, `bilinear`, `superpixel` | `rcd` | How the two colours each pixel did not see are found from its neighbours.<br>`rcd` (RCD): ratio corrected demosaicing: sharp, with round stars and the fewest colour fringes; for most frames.<br>`vng` (VNG): variable number of gradients: interpolates along the directions of least change.<br>`bilinear` (Bilinear): the mean of the nearest pixels of each colour: soft, with colour fringes at stars; the flux of each colour is kept closest.<br>`superpixel` (Superpixel): each cell of 2 × 2 pixels becomes one pixel: half the width and height, nothing interpolated; the astrometric solution is removed. |
| Bayer pattern | `pattern` | Debayering | one of `auto`, `RGGB`, `BGGR`, `GRBG`, `GBRG` | `auto` | The colours of the top left cell of 2 × 2 pixels.<br>`auto` (From the frame): the colour filter array of an XISF file, else BAYERPAT moved by XBAYROFF and YBAYROFF and by the row order of a FITS file; a frame without them fails.<br>`RGGB` (RGGB): red at the top left.<br>`BGGR` (BGGR): blue at the top left.<br>`GRBG` (GRBG): green, then red, in the top row.<br>`GBRG` (GBRG): green, then blue, in the top row. |
| Write | `output` | Output | one of `colour`, `channels`, `both` | `colour` | What is written for each frame.<br>`colour` (Colour image): one colour image.<br>`channels` (Channels): the red, green and blue channels as three files, with \_R, \_G and \_B after the suffix.<br>`both` (Both): the colour image and its three channels. |
| Measure the noise | `measure_noise` | Output | `true` or `false` | `true` | Measures the noise of each colour on its own samples, before anything is interpolated, and records it as NOISE00 to NOISE02. Also measures the PSF signal of the colour image, for the weights of Integration, and records it as PSFFLX00 and the keywords beside it. |
| File format | `file_format` | Output | one of `input`, `fits`, `xisf` | `input` | The format of the results; the name of each is the frame's with the suffix and the format's extension.<br>`input` (As the frame): FITS or XISF as the frame is; frames of other formats give FITS.<br>`fits` (FITS): always FITS.<br>`xisf` (XISF): always XISF. |
| Samples | `sample_format` | Output | one of `float32`, `uint16`, `uint32` | `float32` | How the results store their samples. Floating point keeps values below 0 and above 1; the integer formats limit them to 0 to 1, NaN becoming 0.<br>`float32` (32-bit float): keeps every value; for further processing.<br>`uint16` (16-bit integer): half the size; values below 0 are cut.<br>`uint32` (32-bit unsigned integer): values below 0 are cut. |
| Replace results | `overwrite` | Output | `true` or `false` | `false` | Replaces results that exist in the output folder. Off, a frame whose result exists fails. A frame itself is never replaced. |
| Stop at a failure | `stop_on_error` | Output | `true` or `false` | `false` | Stops at the first frame that fails; the frames after it are not started. Off, the other frames are done. |

<!-- END GENERATED PARAMETERS debayer -->

<!-- BEGIN GENERATED PREPROCESSING debayer -->

Preprocessing takes these settings otherwise. Where one has no effect and is not at its default,
the check of the run warns.

| Identifier | In Preprocessing |
|---|---|
| `output` | the debayered lights are always colour images; `channels` and `both` say which stacks are written |
| `file_format` | no effect; the file format of the run decides (`--format`) |
| `overwrite` | no effect; the run's choice for existing results decides (`--existing`) |
| `stop_on_error` | no effect; a frame that fails never stops the others |

<!-- END GENERATED PREPROCESSING debayer -->

The window starts with the values of the table and then keeps every option as you last used it. It has
the field Suffix in addition. The command of its own takes the defaults of the table, with hyphens in
the names (`--sample-format`), and Preprocessing the values of its preset. Besides what the second
table says, they differ from the first in these points:

| | `starbench-cli debayer` | `starbench-cli preprocess` |
|---|---|---|
| `method` | | `bilinear` in the preset Quick, `rcd` in Balanced and Thorough |
| `measure_noise` | `--no-noise` switches it off | |
| `file_format` | `--format`; without it as the frame | |
| Suffix | `--suffix` | always `_debayered` |

## Method

1. The Bayer pattern is taken from your choice or read from the frame (`debayer_pattern`).
2. With `measure_noise` the noise of each colour is measured on the raw samples (`mosaic_noise`).
3. Samples without a value are filled for the interpolation (`prepare_mosaic`). Superpixel leaves this
   step out.
4. The missing colours are found with the chosen method. VNG and RCD start from the bilinear image and
   keep it at the edges of the frame (`bilinear`, `vng`, `rcd`).
5. Every sample the sensor measured is put back unchanged into its colour, and pixels without a value
   become NaN (`debayer_image`). Superpixel leaves this step out.
6. The header is brought up to date and the files are written (`debayer_image`, `debayer_frames`).

Code: `engine/src/frames/debayer.cpp`, functions `debayer_pattern`, `mosaic_noise`, `prepare_mosaic`,
`bilinear`, `vng`, `rcd`, `debayer_image` and `debayer_frames`.

## Mathematics

These symbols hold for all methods; those of one method stand in its section.

| Symbol | Meaning |
|---|---|
| $M(p)$ | The sample of the raw frame at the pixel $p = (x, y)$; $x$ counts from the left and $y$ from the top, both from 0 |
| $R$, $G$, $B$ | The three colours of the result |
| $K$ | A colour that is looked for at a pixel: red, green or blue |
| $d$ | A step to a neighbouring pixel; N, S, W and E are the steps up, down, left and right, NW, NE, SW and SE the diagonal ones |
| $g_d$ | The gradient in the direction $d$: how much the samples change there |

### The Bayer pattern

A pattern is a cell of 2 × 2 pixels that repeats over the frame, with one red, one blue and two green
pixels. Its four letters give the top row and then the bottom row, as the image stands in Starbench.

With `auto` the pattern comes from the colour filter array of an XISF file, or else from the keyword
BAYERPAT. BAYERPAT is moved by the offsets $x_0$ (XBAYROFF) and $y_0$ (YBAYROFF); an offset that is
missing or not a whole number counts as 0. The colour at $(x, y)$ is that of the cell of BAYERPAT at the
column and row

$$
(x + x_0) \bmod 2, \qquad (y + y_0 + u) \bmod 2
$$

Code: `engine/src/frames/colour_filter_array.cpp`, functions `read_cfa_pattern` and `shifted`.
Source: [S7] for the colour filter array and [S8] for the keywords; $u$ is Starbench's derivation: row
$y$ of the image is row $n - 1 - y$ of a file stored from the bottom up, which is even or odd as
$y + n - 1$ is.

$u$ is $n - 1$, with $n$ the height, for a FITS file whose keyword ROWORDER says that it is stored from
the bottom up, and 0 otherwise.

Cropping, mirroring or turning a raw frame by quarter turns in Starbench moves BAYERPAT with the pixels.

The methods below ask only which colour a pixel has. They work alike for all four patterns.

### Superpixel

Each cell becomes one pixel. $c_R$, $c_{G1}$, $c_{G2}$ and $c_B$ are the red, the two green and the
blue pixel of the cell:

$$
R = M(c_R), \qquad G = \frac{M(c_{G1}) + M(c_{G2})}{2}, \qquad B = M(c_B)
$$

Code: `engine/src/frames/debayer.cpp`, function `debayer_image`.
Source: [S1].

An odd last column or row is left out.

### Bilinear

A missing colour $K$ is the mean of the samples of this colour among the eight neighbours, with the
weights $w_d$:

$$
K(p) = \frac{\sum_d w_d M(p + d)}{\sum_d w_d}, \qquad
w_d = 2 \text{ for N, S, W, E}, \quad w_d = 1 \text{ for NW, NE, SW, SE}
$$

Code: `engine/src/frames/debayer.cpp`, function `bilinear`.
Source: [S1] for the method, [S2] for the weights.

Both sums run over the neighbours of the colour $K$ inside the frame.

### VNG

VNG stands for variable number of gradients. It averages only in directions in which the image changes
little, and so does not blur across an edge. The threshold adapts to every pixel: where
the image is even, most or all of the eight directions count, and at an edge those along it.

#### The formulas of VNG

| Symbol | Meaning |
|---|---|
| $G_1$, $G_2$ | The green of the rows with red and the green of the rows with blue, treated as separate colours |
| $F_K(p)$ | A first estimate of the colour $K$, one of these four, at $p$ |
| $a_t$, $b_t$, $e_t$ | The two places and the exponent of the term $t$ of a gradient |
| $T$ | The threshold for the gradients |
| $D$ | The set of the directions used, with $\lvert D \rvert$ members |

The estimates $F_K(p)$ come from the bilinear formula above; for the colour of the pixel itself the
estimate is its sample. The gradient of each of the eight directions is a sum of differences between
samples of the same colour near $p$:

$$
g_d = \sum_{t} 2^{e_t} \left\lvert M(p + a_t) - M(p + b_t) \right\rvert
$$

The sum runs over the terms $t$ of a fixed table that count for the direction $d$. Each term is a pair
of places $a_t$ and $b_t$ within two pixels of $p$, with an exponent $e_t$ of 0 or 1. Of the 64 pairs
in the table the code uses those whose two places have the same of the four colours, 32 at every pixel.

The directions whose gradient is small enough are used:

$$
T = \min_d g_d + \tfrac{1}{2} \max_d g_d, \qquad D = \lbrace d : g_d \le T \rbrace
$$

The direction with the smallest gradient is always among them. At a red or blue pixel, green is the
sample plus the mean difference of the colours in these directions:

$$
G(p) = M(p) + \frac{1}{\lvert D \rvert} \sum_{d \in D}
\left( \frac{F_{G_1}(p + d) + F_{G_2}(p + d)}{2} - \frac{M(p) + M(p + 2d)}{2} \right)
$$

At a green pixel the same step moves the sample half way to the other green $G'$, so that the two greens
fit together:

$$
G(p) = M(p) + \frac{1}{2 \lvert D \rvert} \sum_{d \in D}
\left( F_{G'}(p + d) - \frac{M(p) + M(p + 2d)}{2} \right)
$$

Red and blue follow from their differences to this green, which change less than the colours
themselves. The mean runs over the neighbours of the colour $K$: the four diagonal ones at a red or
blue pixel, the two in the row or in the column at a green one:

$$
K(p) = G(p) + \underset{d}{\mathrm{mean}} \left( M(p + d) - G(p + d) \right)
$$

Code: `engine/src/frames/debayer.cpp`, function `vng`, type `VngTerm`.
Source: [S3] for the method; [S4] for the table of gradients, the two separate greens and the way to
red and blue.

At the end the measured greens replace the moved ones. The outer three pixels of the frame stay
bilinear.

### RCD

RCD stands for ratio corrected demosaicing. It finds out along which line the image is smoother and
interpolates along that line, which keeps edges sharp and stars nearly free of false colour. Green comes
first, corrected by the ratio of the brightness here to that around; red and blue then follow from their
differences to green.

#### The formulas of RCD

| Symbol | Meaning |
|---|---|
| $z(p)$ | The sample taken to the range 0 to 1, with $M_{\min}$ and $M_{\max}$ the smallest and the largest sample of the frame |
| $\varepsilon$ | $10^{-5}$, which keeps divisions from failing |
| $h_d$, $q_d$ | The answer of a filter to fine structure along $d$, and its sum over three pixels |
| $\theta$, $\theta'$ | The share of the second line of a pair, from 0 to 1, and the same after the look at the neighbours |
| $l$ | The low-pass value: the brightness around a pixel |
| $\hat{G}_d$, $\hat{K}_d$ | The estimate from the direction $d$ of green and of the difference $K - G$ |
| $V$, $H$, $P$, $Q$ | Estimates along the column, the row, the diagonal NW–SE and the diagonal NE–SW |

**Range.** The samples are taken to 0 to 1, so that the small constants of the method mean the same for
frames of any range:

$$
z(p) = \frac{M(p) - M_{\min}}{M_{\max} - M_{\min}}
$$

Code: `engine/src/frames/debayer.cpp`, functions `rcd` and `rcd_band`.
Source: [S6].

**Direction.** A filter that answers to fine structure is applied along a line with the step $d$:

$$
h_d(p) = \Big( z(p - 3d) - z(p - d) - z(p + d) + z(p + 3d)
- 3 \left( z(p - 2d) + z(p + 2d) \right) + 6 z(p) \Big)^2
$$

It is summed over three pixels along the same line. For the pair column and row, with the steps
S and E, the shares are

$$
\theta = \frac{q_S}{q_S + q_E}, \qquad
q_d = \max \left( \varepsilon^2, h_d(p - d) + h_d(p) + h_d(p + d) \right)
$$

Code: `engine/src/frames/debayer.cpp`, function `rcd_band`.
Source: [S5].

A $\theta$ near 1 means much structure along the column, so the row is the better line. For the two
diagonals the same is done with the steps SE and SW, at red and blue pixels. $\theta'$ is the mean of
$\theta$ over the four diagonal neighbours if that mean is further from ½ than $\theta$ itself, else
$\theta$. The clearer answer counts.

**Green at red and blue pixels.** The low-pass value $l$ is a local brightness:

$$
l(p) = z(p) + \tfrac{1}{2} \sum_{d \in \lbrace N, S, W, E \rbrace} z(p + d)
+ \tfrac{1}{4} \sum_{d \in \lbrace NW, NE, SW, SE \rbrace} z(p + d)
$$

Each of the four straight directions gives an estimate: the green neighbour, corrected by the ratio of
the brightness here to that between here and two pixels on. This is the ratio the method is named after:

$$
\hat{G}_d = z(p + d) \frac{2 l(p)}{\varepsilon + l(p) + l(p + 2d)}
$$

The gradient of a direction is

$$
g_d = \varepsilon + \lvert z(p + d) - z(p - d) \rvert + \lvert z(p) - z(p + 2d) \rvert
+ \lvert z(p + d) - z(p + 3d) \rvert + \lvert z(p + 2d) - z(p + 4d) \rvert
$$

Two opposite estimates are joined so that the one with the smaller gradient counts more, and the two
lines by the share $\theta'$:

$$
V = \frac{g_S \hat{G}_N + g_N \hat{G}_S}{g_N + g_S}, \qquad
H = \frac{g_E \hat{G}_W + g_W \hat{G}_E}{g_W + g_E}, \qquad
G(p) = (1 - \theta') V + \theta' H
$$

Code: `engine/src/frames/debayer.cpp`, functions `rcd_band` and `interpolate`.
Source: [S5].

**Red and blue.** The colour $K$ is found from its difference to green. Estimate and gradient of a
direction are

$$
\hat{K}_d = K(p + d) - G(p + d), \qquad
g_d = \varepsilon + \lvert K(p + d) - K(p - d) \rvert + \lvert K(p + d) - K(p + 3d) \rvert
+ \lvert G(p) - G(p + 2d) \rvert
$$

First red is found at the blue pixels and blue at the red ones, along the two diagonals:

$$
P = \frac{g_{SE} \hat{K}_{NW} + g_{NW} \hat{K}_{SE}}{g_{NW} + g_{SE}}, \qquad
Q = \frac{g_{SW} \hat{K}_{NE} + g_{NE} \hat{K}_{SW}}{g_{NE} + g_{SW}}, \qquad
K(p) = G(p) + (1 - \theta') P + \theta' Q
$$

Then both are found at the green pixels, along the column and the row, where every neighbour now has a
value:

$$
V = \frac{g_S \hat{K}_N + g_N \hat{K}_S}{g_N + g_S}, \qquad
H = \frac{g_E \hat{K}_W + g_W \hat{K}_E}{g_W + g_E}, \qquad
K(p) = G(p) + (1 - \theta') V + \theta' H
$$

Code: `engine/src/frames/debayer.cpp`, functions `rcd_band` and `interpolate`.
Source: [S5].

**Back to the range of the frame.** A value below 0 becomes 0, and the range is undone:

$$
K_{\text{result}}(p) = \max(0, K(p)) (M_{\max} - M_{\min}) + M_{\min}
$$

Code: `engine/src/frames/debayer.cpp`, function `rcd_band`.
Source: [S5], through `rcd_band`, the ported function, for the limit at 0; the rest is Starbench's
derivation: the first step solved for the sample.

The outer nine pixels of the frame stay bilinear.

### Noise of each colour

Interpolation averages neighbours and so smooths the noise. A noise measured on the result would be too
small and would give the frame too much weight in [Integration](integration.md). It is therefore
measured on the raw samples: each of the four places of the cell makes an image of its own, whose noise
is found as [Noise estimation](../methods/noise-estimation.md) describes. Red and blue have one place;
green has two, whose noises $\sigma_1$ and $\sigma_2$ give that of green:

$$
\sigma_G = \sqrt{\frac{\sigma_1^2 + \sigma_2^2}{2}}
$$

Code: `engine/src/frames/debayer.cpp`, functions `mosaic_noise` and `plane_noise`.
Starbench's choice: the root of the mean square is the noise of a single green sample.

Superpixel averages the two greens, so there the noise of green is

$$
\sigma_G / \sqrt{2}
$$

Code: `engine/src/frames/debayer.cpp`, function `debayer_image`.
Starbench's derivation: the mean of two samples with independent noise, from the formula for $G$ under
[Superpixel](#superpixel).

### How close the methods come

`tests/debayer_test.cpp` makes frames of a known scene and compares the result with it. For white stars
with a FWHM of 3 pixels, one coloured star and a sharp edge, in all four patterns, it holds the methods
to these limits:

| Limit | Bilinear | VNG | RCD |
|---|---|---|---|
| Largest false colour in a white star, as a share of its peak | 30 % | 15 % | 5 % |
| Largest error of the brightness of a white star in one colour | 1 % | 8 % | 2 % |
| Largest error of the brightness of a coloured star in one colour | 1 % | 30 % | 13 % |
| Largest error of the width of a star | 15 % | 3 % | 1.2 % |
| Largest error of the position of a star, in pixels | 0.02 | 0.02 | 0.02 |
| Root mean square of the error at a sharp edge, in units of the samples | 0.08 | 0.05 | 0.03 |

These are limits of the test on made-up frames without noise, not measurements of real ones.

## Edge cases, NaN and colour

- **NaN and infinite samples** take no part. Bilinear, VNG and RCD first fill the place with the
  mean of the finite samples of the same colour within two pixels, both greens counting as one
  colour, or without any with the median of that colour in the frame, or 0 if the frame has none of
  that colour. The pixel itself becomes NaN in all three channels, and its neighbours keep finite
  values. The report counts these pixels.
- **Superpixel** computes each colour from the finite samples of its cell. A colour without any is NaN;
  the other colours of the pixel keep their values.
- **Values outside 0 to 1** are kept. Only the integer sample formats limit them to 0 to 1 when the file
  is written, and store NaN as 0.
- **Below the darkest sample.** RCD gives no interpolated value below the smallest sample of the frame,
  except for rounding. VNG can.
- **Small and uniform frames.** VNG needs at least 7 × 7 pixels and RCD at least 19 × 19; smaller
  frames get the bilinear result. So does a frame in RCD whose samples are all equal.
- **Channels.** An image with more than one channel is refused, also one with an alpha channel.
- **Images in memory.** Apply to Active Image and `starbench.debayer_image` in Python read BAYERPAT, into
  which Starbench wrote the pattern of the pixels when it
  [opened the file](../formats/image-files.md#the-colour-pattern-of-a-raw-frame).
- **Selection and mask** have no effect; the whole frame is debayered.

## GPU

Debayer has no GPU path. Everything runs on the CPU, on as many threads as there are cores or as
`--threads` allows. The result is the same bit for bit for every number of threads
(`tests/debayer_test.cpp`).

## From the command line and Python

- `starbench-cli debayer debayered input.xisf --method rcd` writes `input_debayered.xisf` into the
  folder `debayered`; see [Command line](../cli.md). The exit code is 3 if some frames failed.
- `starbench.debayer_frames(["input.xisf"], "debayered", method="rcd")` does the same and returns a
  report with the pattern, the noise and the warnings of each frame; see [Python](../python.md).
- `starbench.debayer_image(image, method="rcd")` debayers one image in memory and returns the colour
  image and its report.

## Sources

- [S1] B. K. Gunturk, J. Glotzbach, Y. Altunbasak, R. W. Schafer and R. M. Mersereau, "Demosaicking:
  color filter array interpolation", IEEE Signal Processing Magazine 22 (2005), 44-54. Used for:
  superpixel and bilinear.
- [S2] H. Knutsson and C.-F. Westin, "Normalized and differential convolution: methods for
  interpolation and filtering of incomplete and uncertain data", Proceedings of the IEEE Conference
  on Computer Vision and Pattern Recognition (1993), 515-523. Used for: the weights of bilinear,
  which at the edges of the frame use the neighbours there are (normalised convolution).
- [S3] E. Chang, S. Cheung and D. Pan, "Color filter array recovery using a threshold-based variable
  number of gradients", Proc. SPIE 3650 (1999), 36-43. Used for: VNG.
- [S4] librtprocess, https://github.com/CarVac/librtprocess, GPL-3.0-or-later: VNG by Ingo Weyrich,
  after dcraw by Dave Coffin (`vng4.cc`, `bayerhelper.h`), as the copy of its function in LibRaw shows,
  https://github.com/LibRaw/LibRaw. Used for: the code of VNG, with the table of gradients, the two
  separate greens and red and blue from differences.
- [S5] Luis Sanz Rodríguez, "Ratio Corrected Demosaicing", release 2.3, 2017,
  https://github.com/LuisSR/RCD-Demosaicing, GPL-3.0, ported from `rcd.cc` of librtprocess by Luis Sanz
  Rodríguez and Ingo Weyrich, GPL-3.0-or-later. Used for: the code of RCD.
- [S6] Siril, https://siril.org, GPL-3.0-or-later. Used for: taking the samples to 0 to 1 by the
  smallest and largest sample of the frame before RCD.
- [S7] XISF Version 1.0 Specification, revision 2 (version 1.02, October 2026), section 11.5. Used
  for: the colour filter array of an XISF file.
- [S8] Conventions documented publicly by capture programs, not part of the FITS Standard. Used for: the
  keywords BAYERPAT, XBAYROFF, YBAYROFF and ROWORDER.

The two methods with ported code:

- `rcd`, the default: ratio corrected demosaicing by Luis Sanz Rodríguez (version 2.3), ported from
  librtprocess (GPL-3.0-or-later; the algorithm GPL-3.0). It estimates the direction of edges
  from the local discrimination of vertical and horizontal gradients, fills green along them with
  ratios of low-pass filtered values, and red and blue from colour differences. It keeps stars round
  and gives the fewest colour fringes. It works in bands of 128 rows with a border of 9, so that the
  result does not depend on the number of threads, and on samples normalised to 0..1 by the
  frame's minimum and maximum, as its constants expect.
- `vng`: variable number of gradients (E. Chang, S. Cheung and D. Pan, Proc. SPIE 3650, 1999),
  ported from librtprocess (after dcraw). For each pixel eight gradients in the directions around it
  are measured, and the colour differences of the directions whose gradient is below a threshold
  are averaged. Changed in the port: the measured greens are kept as they were.

The ports of RCD and VNG were
checked line by line against their originals.

[Licensing](../licensing.md) has more on the ported code.

## See also

- [Cosmetic Correction](cosmetic_correction.md), the step before
- [Star Alignment](star_alignment.md), the step after
- [Preprocessing](preprocess.md), which runs all steps
- [Noise estimation](../methods/noise-estimation.md) and [Frame weights](../methods/frame-weights.md)
