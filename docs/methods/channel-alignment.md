<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Channel alignment

Used by: [Star Alignment](../procedures/star_alignment.md),
[Drizzle Integration](../procedures/drizzle_integration.md),
[Registration record files](../formats/registration-record.md)

The red, green and blue of a colour frame do not lie exactly on each other: the air and the optics
shift them a little, by another amount in every frame. In a stack this shows as coloured fringes on
the stars. The option **Channels separately** (`align_channels`) of Star Alignment measures the
shift of each colour in each frame and takes it out while the frame is aligned.

## Symbols

| Symbol | Meaning |
|---|---|
| $p$ | position in the reference, in pixels |
| $q_c$ | the same place of the sky in channel $c$ of the frame |
| $T$ | transformation of the whole frame ([Star matching](star-matching.md)) |
| $m$ | centre of the frame, in pixels |
| $s_c$ | shift of channel $c$, in pixels (`shift_x`, `shift_y`) |
| $k_c$ | scale of channel $c$ about the centre (`scale`) |
| $p_i$ | position of star $i$ in the target, the green channel of the reference |
| $q_i$ | position of its partner in the channel |
| $u_i$ | place of star $i$ in the frame, measured from the centre |
| $o_i$ | offset of its partner from that place |
| $w_i$ | weight of the pair, as in [Star matching](star-matching.md#fitting-the-transformation) |
| $r$ | parameter `match_radius`, in pixels |
| $R$ | radius of the first search, in pixels |
| $n_{\min}$ | least number of pairs |

## Why the colours lie apart

**The air** bends blue light more than red [S1], like a weak prism, and the more so the lower the
object stands. In a colour camera the centres of the three filters lie near 460, 530 and 610 nm.
Computed with the formulas given in [S2] for dry air at 15 °C and sea level pressure, the colours
are then this far apart:

| Altitude | blue to red | blue to green | green to red |
|---|---|---|---|
| 20° | 1.90″ | 1.09″ | 0.80″ |
| 30° | 1.19″ | 0.69″ | 0.51″ |
| 45° | 0.69″ | 0.40″ | 0.29″ |
| 60° | 0.40″ | 0.23″ | 0.17″ |

At 1″ per pixel, blue and red are 1.2 pixels apart at an altitude of 30°. The shift points along the
line from the horizon to the zenith, which turns against the stars during the night. So each frame
has a shift of its own. The program does not compute these values; it measures the shift from the
stars.

**The optics** can make the image a little larger in one colour than in another. For camera lenses,
differences of 0.0004 to 0.0008 between blue and green have been measured [S3]. A difference of
0.0001 already moves a star 3000 pixels from the centre by 0.3 pixels. This is the same in every
frame, but a frame that is turned or shifted against the reference carries it to other places.

## When to switch it on

Switch it on for frames of a colour camera if the stars of the stack have one red and one blue side,
above all for objects low in the sky, small pixels against the sky, and lenses. It costs time: three
more star measurements per frame. For mono frames it does nothing, because each filter is a frame of
its own and is aligned by itself anyway.

The alignment is done in each frame, before the stack. In the finished stack the shifts of all
frames are already mixed, and one shift per colour cannot take them apart again.

## The model

Each channel gets a shift and a scale of its own on top of the transformation of the whole frame:

$$
q_c = m + k_c \left(T(p) - m\right) + s_c
$$

Code: `engine/src/frames/channel_alignment.cpp`, function `channel_transform`.
Starbench's choice: the shift takes the effect of the air, which is nearly the same everywhere in a
frame, the scale that of the optics. The three numbers can be measured from few stars, and all
channels share the turn, the perspective and the distortion of the frame.

The scale is taken about the centre of the frame, although the axis of the optics may lie elsewhere.
This makes no difference: a scale about another point is the same scale about the centre plus a
shift.

With $s_c = (0, 0)$ and $k_c = 1$ the transformation of the channel is that of the frame. If $T$
includes a [distortion spline](distortion-spline.md), its correction is multiplied by $k_c$ as well,
so the formula holds exactly.

## The target

All channels of all frames are aligned to one target: the stars in the green channel of the
reference. The red and blue of the reference are aligned to it too. So all colours of the stack
meet, whatever the shifts in the reference itself were. The reference's green stays as it is.

Green has the best signal in a colour camera. The [luminance](colour-spaces.md#luminance) would be a
worse target, because in it the place of a star shifts with the colour of the star. The origin of
this choice is named under [Sources](#sources).

If the reference is a mono image without a colour mosaic, the target is all its stars.

## Measuring the stars of a channel

Each channel is measured as a mono image with the same settings as the frame, and the 2000 brightest
stars are kept (see [Star profiles](star-profiles.md)).

A raw frame with a colour mosaic has no full channels yet. Each colour is then measured on a plane
of half the size, with one sample for each cell of 2 × 2 pixels; for green it is the mean of the two
green pixels. The position is taken back to the pixels of the mosaic:

$$
x = 2 x' + \bar{\delta} - \frac{1}{2}
$$

Code: `engine/src/frames/registration.cpp`, function `measure_channel`.
Starbench's derivation: from the centres of the pixels at $(0.5, 0.5)$, by taking the sample of a
cell to stand at the mean of its pixels.

$x'$ is the position in the plane of cells, $\bar{\delta}$ the mean column (0 or 1) of the colour in
a cell; the rows go by the same formula.

## Pairs and fit

The stars of the target are carried into the frame with $T$. What is left is a small offset to the
stars of the channel:

$$
u_i = T(p_i) - m, \qquad o_i = q_i - T(p_i)
$$

Code: `engine/src/frames/channel_alignment.cpp`, function `fit_channel`.
Starbench's derivation: from the model, which becomes $o_i = s_c + (k_c - 1) u_i$ in these
quantities.

The first shift is the median of the offsets to the nearest star, taken for each axis by itself
within the radius

$$
R = \max(3 r, 10)
$$

Code: `engine/src/frames/channel_alignment.cpp`, function `fit_channel`.
Starbench's choice: at a low altitude and a fine pixel scale the air can move a colour by several
pixels.

Then each star is paired with the nearest star of the channel within $r$ of the place the model
predicts, the closest pairs first and each star once. The shift and the scale are those with the
smallest sum

$$
\min_{s_c, k_c} \sum_i w_i \left\lvert o_i - s_c - (k_c - 1) u_i \right\rvert^2
$$

Code: `engine/src/frames/channel_alignment.cpp`, functions `fit_pairs` and `fit_channel`.
Starbench's choice: [weighted least squares](least-squares.md#normal-equations) with the weights
used in the matching of whole frames.

Pairs and fit are repeated with the radius narrowed to the scatter by the same rule as in
[Star matching](star-matching.md#fitting-the-transformation), until the pairs no longer change, 20
times at most. The [errors of the shift and the scale](least-squares.md#errors-of-the-result) follow
from the scatter of the pairs (`shift_error`, `scale_error`).

## Channels with few stars

| Pairs | Result (`fit`) |
|---|---|
| fewer than $n_{\min}$ | `none`: the channel keeps the transformation of the frame, with a warning |
| $n_{\min}$ to 7 | `shift`: only the shift, $k_c = 1$ |
| 8 or more | `shift_and_scale` |

Code: `engine/src/frames/channel_alignment.cpp`, function `fit_channel`.
Starbench's choice: in a simulation with a lateral colour of 0.0004 and 0.0006, the fit with the
scale was off the truth by half as much as the shift alone, already from 10 pairs on.

$n_{\min}$ is the parameter `minimum_pairs` of the matching, at least 3; the default is 6. If it is
set above 7, there is no fit of the shift alone. A channel without signal, such as blue behind a
filter that passes only red, ends with `none`.

## Resampling and drizzle

Each channel is [resampled](interpolation.md) once, directly with its combined transformation, so a
frame is interpolated no more often than without the option. Only the red and blue of a colour
reference, which otherwise stays as it is, are interpolated once.

A frame that is still a colour mosaic is resampled as a whole. The shifts and scales of its colours
are written into the [registration record](../formats/registration-record.md) and used by Drizzle
Integration, which moves each pixel by the transformation of its colour.

Code: `engine/src/frames/channel_alignment.cpp`, function `resample_channels`;
`engine/src/frames/registration_record.cpp`, function `channel_transforms`.

## Edge cases

- With the option off, no channel is measured, and all channels of a frame share its transformation.
- Only images of three channels and colour mosaics are treated; other frames are aligned as a whole.
- The whole frame must match first. If it does not, its channels are not measured either.
- Stars of the target whose place in the frame is not finite are left out.
- The filter of a channel passes a range of wavelengths, and the air spreads a star within it too.
  No alignment takes that out.

## Accuracy

The option runs on the CPU. `tests/channel_alignment_test.cpp` checks on synthetic colour frames of
640 × 480 pixels whose channels have known shifts and scales:

- With 600 stars, the transformation of each channel is within 0.04 pixels of the true one anywhere
  in the frame; with 30 stars within 0.15 pixels.
- In both cases the colours lie on each other at least as well as with a full transformation for
  each channel.
- A stack of four such frames, one of them after a meridian flip: red and blue lie within 0.03
  pixels of green. With the option the FWHM of the three channels also agree within 0.05 pixels.
  Without it red is more than 0.2 and blue more than 0.5 pixels off.

## Sources

- [S1] A. V. Filippenko, "The importance of atmospheric differential refraction in
  spectrophotometry", PASP 94 (1982), 715, doi:10.1086/131052 (the abstract read; the formulas
  as given by the next).
  Used for: the effect of the air.
- [S2] B. Wehbe, A. Cabral, L. Sbordone and G. Ávila, "On-sky measurements of atmospheric dispersion:
  II. Atmospheric models characterization", MNRAS, 2021, arXiv:2103.02273, section 2: the
  differential refraction and the refractive index of air with its corrections.
  Used for: the table of the distances between the colours.
- [S3] Lensfun, "Calculating lens transversal chromatic aberration",
  https://lensfun.github.io/calibration-tutorial/lens-tca.html: measured scale differences of the
  colours of camera lenses.
  Used for: the size of the lateral colour.
- Read as well, nothing taken: Pleiades Astrophoto (J. Conejero), "Arbitrary Distortion
  Correction with StarAlignment", undated,
  https://pixinsight.com/tutorials/sa-distortion/index.html;
  Pleiades Astrophoto, PixInsight forum, thread "WBPP - Is this a bug in the new option to
  debayer separate RGB channels for CFA images?", 2022-07-05 and 2022-07-06,
  https://pixinsight.com/forum/index.php?threads/wbpp-is-this-a-bug-in-the-new-option-to-debayer-separate-rgb-channels-for-cfa-images.18778/;
  Pleiades Astrophoto, PixInsight forum, thread "Artifacts at bright stars", 2023-11-13 and
  2023-11-14, https://pixinsight.com/forum/index.php?threads/artifacts-at-bright-stars.22082/.
- Read, nothing taken: Siril source (commit 6eda4f8d, 2026-12-11),
  `src/compositing/align_rgb.c`, `src/registration/applyreg.c`, and its documentation pages
  on the RGB composition, the registration and the commands (https://siril.readthedocs.io);
  Seti Astro Suite Pro source (commit f7ae9f47, 2026-12-09), `src/setiastro/saspro/rgbalign.py`,
  `planetary_stacker.py`, `ser_stacker.py`.

Read for the colours of a colour frame, from their documentation and
source: Siril (team free-astro, GPL-3.0-or-later, https://gitlab.com/free-astro/siril) and Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
https://github.com/setiastro/setiastrosuitepro). No code of either is used here. Taken from them: green as the target, as Seti Astro Suite
Pro does.
