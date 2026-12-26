<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Convert to sRGB

`convert_to_srgb` · Menu: Colour · Linear data: no · GPU: CPU only

Convert to sRGB reads the ICC colour profile of an image and turns its samples into the sRGB samples
of the same colours. An image in Display P3 or ProPhoto RGB, for example, is then shown as it was meant.

## When to use it

- Starbench takes the samples of every colour image as sRGB. A picture made in another colour space
  therefore looks wrong, mostly too pale, until it is converted. Its profile stays with it unused.
- Convert first, before any other step: every step after it reads the samples as sRGB.
- The image is stretched already. The tone curve of a profile does not fit linear data, such as a
  stack straight from the integration: converting it changes the brightness, and the result is no
  longer linear.
- An image without a colour profile needs no conversion, and neither does one whose profile is sRGB.
  The process refuses both and changes nothing.
- To change the colours to your taste, use [Colour Balance](colour_balance.md) or
  [Saturation](saturation.md) instead.

## In the program

The process acts on the whole image, always: on the pixels of every layer, hidden ones and those in
groups included, whichever layer is active and whatever is selected. Otherwise a part of the image
would keep its old samples while the profile that explains them is gone. Masks and the selection stay
as they are. It cannot be an adjustment layer, and it does not act on a mask: leave **Edit Mask**
first. With several layers the history says on how many it acted.

In the window, the target line names all layers and offers no choice. The preview shows what **Apply**
gives, also outside a selection. A message names the profile and says how many pixels have colours that
sRGB does not hold. Python does not pass this message on.

When you open an image that is stretched already and has another profile, Starbench offers this
conversion: **Convert to sRGB** applies it with the defaults, **Leave as It Is** changes nothing. For an
image that looks linear it only says which profile the image has; if the image is stretched already, apply
the process yourself. See
[Opening and saving](../user/opening-and-saving.md#colour-profiles).

Starbench never converts by itself: neither opening nor saving an image nor any other step turns its
samples into sRGB. XISF and TIFF files keep the profile, see
[What a file keeps](../formats/image-files.md#what-a-file-keeps).

## Parameters

<!-- BEGIN GENERATED PARAMETERS convert_to_srgb -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Colours outside sRGB | `outside_colours` | one of `desaturate`, `keep` | `desaturate` | What becomes of colours that sRGB does not hold.<br>`desaturate` (Desaturate): They move towards the grey of the same luminance until they fit into 0 to 1. What is brighter than white becomes white.<br>`keep` (Keep): They get values below 0 or above 1, which a later step can bring back. Refused if more than half of a channel would lie above 1, because Starbench takes such an image for one in data numbers. |

<!-- END GENERATED PARAMETERS convert_to_srgb -->

**Desaturate** makes such a colour paler and keeps its hue and luminance. A colour brighter than white,
which an image with samples above 1 can hold, becomes white. The result always lies in 0 to 1.

**Keep** leaves a value below 0 or above 1 for the next step. A file with whole numbers cannot hold such
values and limits them, which can shift the hue. If more than half of the samples of a channel would lie
above 1, as in a picture filled with a pure red, **Keep** is refused: the processes that need 0 to 1 would
take the image for one in [data numbers](../methods/value-ranges.md#images-in-data-numbers) and refuse it.
An export counts the samples of all channels together. If more than half of them lie above 1, as in a
picture filled with magenta, it divides the image by 65535, and the file is black.

**Keep** is checked in each layer by itself, so several layers that pass can still show such a picture
together; choose **Desaturate** then.

## Method

1. The profile is read. It is taken by its numbers and never by its name, since any profile can call
   itself sRGB.

   Code: `engine/src/io/colour_profile.cpp`, function `read_matrix_profile`.

2. If it is sRGB, the process stops with a message. It counts as sRGB if each of its nine colorant
   numbers lies within 0.002 of that of sRGB, and each of its tone curves within 1/255 of the curve of
   sRGB, measured in the encoded sample.

   Code: `engine/src/io/colour_profile.cpp`, function `is_srgb`.

3. Each channel is decoded to linear light by the tone curve of the profile.

   Code: `engine/src/io/colour_profile.cpp`, type `ToneCurve`.

4. A matrix takes the light from the red, green and blue of the profile to those of sRGB.

   Code: `engine/src/io/colour_profile.cpp`, function `linear_to_srgb`.

5. With **Desaturate**, a colour outside 0 to 1 moves towards the grey of its luminance until it fits.

   Code: `engine/src/channels/lightness.h`, function `move_into_range`.

6. The samples are encoded with the curve of sRGB, and the image gets the sRGB profile that Starbench
   makes itself.

   Code: `engine/src/processes/convert_to_srgb.cpp`, function `compute`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $v_c$ | encoded sample of channel $c$ (red, green or blue) |
| $T_c$ | tone curve of the profile for channel $c$ |
| $l_c$ | linear light of channel $c$ in the profile's colour space |
| $P$ | matrix whose columns are the colorants of the profile, as XYZ relative to D50 |
| $S$ | the same for sRGB |
| $M$, $m_{ic}$ | matrix from the profile's linear light to that of sRGB, and its number in row $i$ and column $c$ |
| $s_i$ | linear sRGB of channel $i$ |
| $Y$ | luminance of the converted colour |
| $\kappa$ | factor of the distance from grey, from 0 to 1 |
| $E$ | encoding of sRGB |
| $w_i$ | converted sample |
| $g$, $a$, $b$, $c$, $d$, $e$, $f$ | parameters of a tone curve given as a formula |

$$
l_c = T_c(v_c), \qquad s = M \thinspace l, \qquad M = S^{-1} P
$$

Code: `engine/src/io/colour_profile.cpp`, function `linear_to_srgb`;
`engine/src/processes/convert_to_srgb.cpp`, type `Conversion`.
Source: [S1] for the model of tone curves and a matrix; the inverse for sRGB is
Starbench's derivation: from the same model with the colorants of sRGB, solved for its linear light.

Both sets of colorants are given for the white D50, so white goes to white without a further
adaptation. This is the relative colorimetric rendering. The colorants of sRGB come from its primaries
and its white in [S3], adapted to D50 by the Bradford transform.

The numbers of a profile are rounded to 1/65536, so its colorants do not add up to D50 exactly, and a
grey would get a slight tint. If the sum lies within 0.001 of D50 and every tone curve ends at 1, each row
is divided by its sum:

$$
m_{ic} \leftarrow \frac{m_{ic}}{m_{i1} + m_{i2} + m_{i3}}
$$

Code: `engine/src/io/colour_profile.cpp`, function `linear_to_srgb`.
Starbench's choice: with rows that add up to 1, a pixel with three equal linear values gives exactly
that value three times. White stays white and a grey stays a grey. The curves have to end at 1 because
white is made of their last values. They may be off by 4/65536, which covers the rounding of their numbers:
1/65535 for a table, and $(g + 0.5)/65536$ for a formula with the exponent $g$. A profile that misses one of
the two conditions is converted as it is written.

A tone curve is stored in one of these forms. A table has its entries at equal distances from 0 to 1,
with straight lines between them. A table without entries is the identity, and one entry is the
exponent $g$ of $v^g$. A formula has one of five shapes, of which this is the longest:

$$
T(v) = \begin{cases}
(a v + b)^g + e & v \ge d \cr
c v + f & v < d
\end{cases}
$$

Code: `engine/src/io/colour_profile.cpp`, functions `tone_curve` and `formula_value`.
Source: [S1], sections 10.6 and 10.18 with table 68; [S2] for profiles of version 2.

The specification defines a curve from 0 to 1 only. Samples outside go on without a jump:

$$
T(v) = 2 \thinspace T(0) - T(-v) \quad \text{for } v < 0
$$

Code: `engine/src/io/colour_profile.cpp`, type `ToneCurve`, function `operator()`.
Starbench's choice: for a curve through 0 this is the symmetry with which Starbench
[decodes sRGB](../methods/colour-spaces.md#decoding-and-encoding-srgb), so no such sample is lost.

Above 1 a formula goes on as it is written. Where it gives more than 1 at 1, its value there is put on 1,
and what follows is moved down by the same amount. A table goes on as a straight line with the slope of its
last thirty-second, because over a single step the rounding of its entries would show.

With **Desaturate**, a pixel with a linear value outside 0 to 1 becomes

$$
s_i \leftarrow Y + \kappa \thinspace (s_i - Y), \qquad
Y = 0.2126 \thinspace s_1 + 0.7152 \thinspace s_2 + 0.0722 \thinspace s_3
$$

Code: `engine/src/channels/lightness.h`, function `move_into_range`.
Source: [S3] for the weights of $Y$; moving towards the grey is Starbench's choice: the hue and the
luminance stay, and only the strength of the colour gives way. $\kappa$ is the largest factor with
which all three values fit. If $Y$ itself lies outside 0 to 1, no colour of this luminance fits: the pixel
becomes white above 1 and black below 0.

$$
w_i = E(s_i)
$$

Code: `engine/src/channels/lightness.h`, function `srgb_encode`.
Source: [S3].

All of it is computed in 64-bit arithmetic and rounded once to a 32-bit float.

## Edge cases, NaN and colour

- NaN: a pixel with a NaN or infinite sample in red, green or blue becomes NaN in all three, because
  each result depends on all of them. So does a pixel whose result is too large for a number.
- Values outside 0 to 1: they are converted like the others. **Desaturate** leaves none, and its message
  counts every pixel it changed to fit. **Keep** can give new ones, and its message counts only the pixels
  that lay within 0 to 1 before. Both count from a distance of 1/65535 on.
- Colour, alpha and further channels: channels after the third stay bit for bit. An image with one or
  two channels is refused. Its profile is passed on, and nothing is said about it.
- Selection and mask: neither limits the process, see [In the program](#in-the-program).
- An image in [data numbers](../methods/value-ranges.md#images-in-data-numbers) is refused, and so is a result
  of **Keep** that would count as one.
- Profiles that cannot be converted: those that convert with tables, those for CMYK, grey or other
  colours than RGB, those whose connection space is not XYZ, versions of the format other than 2 and
  4, tone curves that fall somewhere, and damaged ones. The message says which it is. Convert such an
  image in the program it comes from.
- A profile with tables is not converted even if it holds a matrix too, since its tables take
  precedence over the matrix [S1].
- Flux calibration: the keywords of [Flux Calibration](flux_calibration.md) are removed, since a
  sample then stands for another amount of light.
- If the process fails or is cancelled in one layer, no layer is changed.

**Accuracy.** `tests/convert_to_srgb_test.cpp` compares colours in three colour spaces, Display P3
and ProPhoto RGB among them, with values computed apart from the program from the published numbers of
these spaces. They agree within $10^{-6}$. The number of threads does not change the result.

## GPU

<!-- BEGIN GENERATED GPU convert_to_srgb -->

The process runs on the CPU only.

<!-- END GENERATED GPU convert_to_srgb -->

The conversion is applied once to an image and is quick on the processor, so there is no GPU path.

## From the command line and Python

- `starbench-cli apply convert_to_srgb input.tif output.tif`, with `--outside-colours keep` for the other
  choice. The message goes to the error stream. `starbench-cli header input.tif --properties` shows the name of
  the profile. See [Command line](../cli.md).
- `starbench.convert_to_srgb(image)` converts in place, with `outside_colours="keep"` for the other choice.
  `starbench.colour_profile(image)` says before whether it is needed and possible. See
  [Python](../python.md).

## Sources

- [S1] International Color Consortium, ICC.1:2022, Image technology colour management, Architecture,
  profile format, and data structure, <https://www.color.org>. Used for: the layout of a profile, the
  tone curves (10.6, 10.18), the model of matrix and tone curves (annex F.3), names, the precedence of
  tables.
- [S2] International Color Consortium, ICC.1:2001-04, File Format for Color Profiles,
  <https://www.color.org/ICC_Minor_Revision_for_Web.pdf>. Used for: profiles of version 2 (6.3, 6.5).
- [S3] IEC 61966-2-1 (1999). Used for: the primaries, the white, the transfer function and the weights
  of the luminance of sRGB.

## See also

- [Colour spaces](../methods/colour-spaces.md): the transfer function of sRGB and the luminance.
- [Export](../formats/export.md): why a PNG or JPEG file needs sRGB samples.
- [Values outside 0 to 1](../methods/value-ranges.md)
- [Colour Balance](colour_balance.md), [Saturation](saturation.md)
