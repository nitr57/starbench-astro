<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Compensated clamp

Used by: [Interpolation](interpolation.md),
[Star Alignment](../procedures/star_alignment.md),
[Channel alignment](../procedures/channel_alignment.md),
[Preprocessing](../procedures/preprocess.md),
[Astronomy tools](../procedures/astronomy_tools.md),
[Reproject to Sky Grid](../processes/sky_grid_reprojection.md),
[Crop](../processes/crop.md),
[Rotate](../processes/rotate.md),
[Resample](../processes/resample.md),
[Layers and masks](../user/layers-and-masks.md),
[Export](../formats/export.md)

When an image is moved, turned or scaled, a limit against dark rings around stars changes the light
of the stars. The compensated clamp gives that light back to the pixels near by, so that stars keep
their brightness and colour and still have no rings.

## Symbols

| Symbol | Meaning |
|---|---|
| $P$, $Q$ | pixels of the result |
| $u_P$ | value the kernel gives at $P$, before the limit |
| $c_P$ | value at $P$ after the limit |
| $b_P$ | lower bound of the limit at $P$ |
| $\ell_P$ | light the limit changed at $P$; above 0 where it cut a peak, below 0 where it filled a ring |
| $r$ | radius of the kernel, 2 to 4 samples |
| $f_x$, $f_y$ | widening of the kernel along the columns and the rows of the source image |
| $D$ | derivative of the source point by the position in the result, a matrix of 2 × 2 numbers |
| $E$ | the inverse of $D$ |
| $R_x$, $R_y$ | reach: how many result pixels to each side take part |
| $B_P$ | the box of result pixels around $P$ that take part, $P$ included |
| $h_P(Q)$ | height of the value at $Q$ above the bound of $P$ |
| $g_Q$ | weight of the pixel $Q$; 1 but for one case of the layer transforms |
| $W_P$ | sum of the weighted heights in the box |

## Why the light changes

Bicubic, Mitchell-Netravali and Lanczos kernels have negative lobes. Next to a bright star they push
values below the sky. The limit on the page [Interpolation](interpolation.md) lifts these values to
a lower bound and cuts values above an upper bound. Both change the sum of the star's pixels:

- Next to a star narrower than about 1.6 pixels (full width at half maximum) the limit fills the
  lobes and adds light. On average over shifts by parts of a pixel it is about 9 % for a Gaussian
  star of 1 pixel and 5 % for one of 1.2 pixels.
- It cuts the peak of a broader star by up to 5 % of the star's light.

The numbers were measured in a simulation with Gaussian stars and stand in
`engine/include/starbench/layer_transform.h`. If the seeing differs between the colour channels, the
light changes differently in each, and the star changes its colour.

## The light at a pixel

While the result is computed, the difference is noted at every pixel where the limit acted:

$$
\ell_P = u_P - c_P
$$

Code: `engine/src/sampling/clamped_light.h`, type `ClampedLight`, function `note`.
Starbench's choice: the clamp and the return of its light are Starbench's own, as
`engine/include/starbench/layer_transform.h` states.

The light is taken before $c_P$ is rounded to a 32-bit float; the heights below use the rounded value.

## The reach

A pixel gives its light only to pixels that the same source samples could have reached. The kernel
covers $r f_x$ and $r f_y$ samples to each side in the source image. The inverse of the derivative
carries this box into the result:

$$
R_x = \left\lceil \lvert E_{xx} \rvert \thinspace r f_x + \lvert E_{xy} \rvert \thinspace r f_y \right\rceil, \qquad
R_y = \left\lceil \lvert E_{yx} \rvert \thinspace r f_x + \lvert E_{yy} \rvert \thinspace r f_y \right\rceil
$$

Code: `engine/src/sampling/clamped_light.cpp`, function `light_reach`.
Starbench's derivation: from the half widths of the kernel's box in the source image, mapped by $E$;
the largest extent along an axis is the sum of the magnitudes.

The reach is at least 1 and at most 16. Without scaling or turning it is 3 pixels for Lanczos-3 and
2 for bicubic. It grows where the image is enlarged; with Lanczos-3 the largest reach is met at an
enlargement of a little more than five times. Where $D$ changes over the image, one reach holds for
the whole result, the widest of those measured: at the centre and the corners for a projective
transformation, and in the cells of a grid of 16 pixels for a distortion or a sky grid.

The box $B_P$ reaches $R_x$ columns and $R_y$ rows to each side of $P$. It ends at the edge of the
image, and before a row or a column in which no pixel of the box has a value, such as a gap across
it.

## Giving the light back

The light goes to the pixels of the box in proportion to their height above the bound $b_P$:

$$
h_P(Q) = \max(c_Q - b_P, 0), \qquad
W_P = \sum_{Q \in B_P} g_Q \thinspace h_P(Q)
$$

Code: `engine/src/sampling/clamped_light.cpp`, functions `height_above` and `give_back`.
Starbench's choice: the sky lies at or near the bound and has no height, so the light comes from the
star and goes to the star.

The final value of a pixel adds its shares from every noted pixel whose box holds it:

$$
c'_Q = c_Q + \sum_{P \thinspace : \thinspace Q \in B_P} \ell_P \thinspace g_P \frac{h_P(Q)}{W_P}
$$

Code: `engine/src/sampling/clamped_light.cpp`, function `give_back`.
Starbench's choice: with these shares the light is kept. Summed over $Q$ with the weights $g_Q$, the
shares of one pixel $P$ give $\ell_P \thinspace g_P$, which is what the limit changed there.

So light that the limit added next to a star is taken from the core of the star, and light that it
cut from a peak goes back into the core. The sum of each channel is that of the kernel without a
limit. Because this holds in every channel, the ratios of the colours stay as well.

The result never falls below a floor. A pixel that gives light away ends at or above the lowest
bound $b_P$ among the pixels that take light from it, or at its own $c_Q$ if that is lower. Light
that the floor keeps in a pixel is not taken elsewhere, and the sum is then higher by it. This floor
can lie a little below the pixel's own bound, on the flank of a star next to a ring. On a real
frame, a pixel near the level of the sky ended at most 1.1 times the noise below its own bound, one
on the flank of a star 3.2 times. Next to stars of 500 times the noise with a FWHM of 1 to 2 pixels
it was at most 0.17 times (`engine/include/starbench/registration.h`).

**The weights** $g_Q$ are 1 with one exception. If the bottom layer of a document has no mask, a
layer transform mixes it with black by the share of each pixel that the moved layer covers. There
$g_Q$ is that share, so that the light after the mixing is kept.

## Where the plain clamp stays

- **Masks and the selection** of a document are limited but take nothing back. Their values are
  weights and not light, and they have to stay between 0 and 1.
- **The first result of [Drizzle Integration](../procedures/drizzle_integration.md)**, which serves
  to find outliers, keeps the plain clamp. Giving light back lowers the cores of undersampled stars,
  and the rejection would then take good samples for too bright.
- **Nearest neighbour, bilinear and the cubic B-spline** never overshoot and need no clamp.
- **Copies** by whole pixels, quarter turns and mirror images change no value.

## What it means for the image

- Stars keep their light and their colours. Their shape still changes a little, as with every
  interpolation. With Lanczos-3 and a ringing limit of 0.3, a Gaussian star of 2 pixels gets 2 %
  wider and its peak 3 % lower, one of 1.6 pixels 7 % and 6 %, one of 1.2 pixels 21 % and 14 %. These
  are averages over shifts by parts of a pixel, measured in a simulation
  (`engine/include/starbench/registration.h`).
- The peak of a star narrower than about 1.6 pixels comes out lower than with the plain clamp: by
  8 % at 1 pixel and 4 % at 1.2 pixels, measured in a simulation as well.
- If the stars of the reference have a median width below 1.6 pixels, Star Alignment warns that they
  are undersampled and points to Drizzle Integration, which works from the frames without
  resampling them.

## Edge cases

- **Nothing above the bound in the box, and light was cut** ($\ell_P > 0$ and $W_P = 0$): the light
  stays where it was, and the pixel gets the value of the kernel without the limit. This happens at
  the peak of a star whose nearest samples are equal.
- **Too little above the bound to take from** ($\ell_P < 0$ and $\lvert \ell_P \rvert g_P > W_P$):
  nothing is taken, and the pixel keeps the limited value. There the sum is not kept. In
  the measurements this was met only where the core of a star lies beyond the edge of the result or in
  a gap; the rule does not exclude it elsewhere.
- **Pixels without a value** (NaN or infinite) take no part. Pixels whose source lies outside the
  image count as such until the light is given back; they get their fill afterwards.
- **A sum beyond the largest 32-bit float** stops at that number, so finite samples give a finite
  result.
- **A map without an inverse** gets the largest reach, 16.

## Accuracy

The shares are computed in double precision from the values of the first pass, and a pixel that
takes part is rounded a second time. The result does not depend on the number of threads. The method
runs on the CPU only.

`tests/clamped_light_test.cpp` compares the result with the kernel without a limit, on synthetic
stars of 1 and 1.2 pixels on noise:

- The sum over a channel agrees within a relative difference of $10^{-6}$, under a shift, a turn,
  reductions by 2 and 3 and an enlargement by 2.
- Under a shift every star keeps its light within $2 \cdot 10^{-4}$, and the ratios of its colours
  change by no more than that.
- Under a turn or a scale the light of a single star changes by up to 0.6 % with Lanczos-3 and by up
  to 2 % with bicubic at 45 degrees. That comes from the kernel itself, not from the clamp.

## Sources

The method is Starbench's own, and the code names no published source for it. The sources of the
kernels and of the ringing they cause are on the page [Interpolation](interpolation.md).
