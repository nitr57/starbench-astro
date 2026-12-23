<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# PSF matching

Used by: [Continuum Subtraction](../processes/continuum_subtraction.md),
[Gradient Removal by Reference](../processes/reference_gradient_removal.md),
[Astronomy tools](../procedures/astronomy_tools.md) (PSF Matching and Astro Detective)

PSF matching blurs the sharper of several images until its stars are as wide as those of the
broadest. Where stars differ in width, a difference of two images leaves rings around them. The
tools above share this step to avoid that.

PSF is the point spread function, the shape a point of light gets in the image. Only the sharper
images change. The broadest one is never sharpened, so the matched images are all as blurred as the
worst of them.

## Symbols

| Symbol | Meaning |
|---|---|
| $w$ | width of the stars of the image to be blurred: full width at half maximum (FWHM), in pixels |
| $F$ | the same width in the broadest image; $F \ge w$ |
| $\sigma$ | standard deviation of the Gaussian that the sharper image is blurred with, in pixels |
| $\sigma_T$, $\sigma_R$ | width of the stars of the image and of the reference as a standard deviation, in pixels of the working grid |
| $\sigma_k$ | standard deviation of the blur between image and reference, in pixels of the working grid |
| $v$ | brightness of a pixel of a star above its surroundings; values below 0 count as 0 |
| $r$ | distance of that pixel from the brightest pixel of the star |
| $B$ | resolution of a sky map as a full width at half maximum, in arcseconds |
| $g$ | size of a pixel of the working grid, in arcseconds |
| $q$ | factor on the height of a star's peak after the blur |

## The blur

A star is taken for a Gaussian. Two facts about Gaussians give the blur. A Gaussian falls to half
its height at $\sqrt{2 \ln 2}$ standard deviations from its centre, so its full width at half
maximum is $2\sqrt{2 \ln 2} = 2.3548$ standard deviations. And a Gaussian blurred by a Gaussian is
again a Gaussian, whose variance is the sum of the two variances: the Fourier transform of a
Gaussian is $e^{-\sigma^2 \omega^2 / 2}$, a blur multiplies the transforms, and the exponents add.
With the widths this reads $F^2 = w^2 + (2.3548 \sigma)^2$, and so:

$$
\sigma = \frac{\sqrt{F^2 - w^2}}{2.3548}
$$

Code: `engine/src/channel_matching.cpp`, function `match_channel_psfs`;
`engine/src/processes/continuum_subtraction.cpp`, function `measured_plan`;
`engine/src/astro_detective.cpp`, function `broaden`.
Source: [S1] for blurring the sharper image to the width of the broader before they are
subtracted; the value of $\sigma$ is Starbench's derivation: from the sum of the variances, solved
for $\sigma$.

PSF Matching, Continuum Subtraction and Astro Detective blur with the process
[Gaussian Blur](../processes/gaussian_blur.md), with $\sigma$ as its **Radius** (`radius`). That
process takes no radius below 0.3 pixels. Where $\sigma$ comes out smaller, the image is left as it
is. The widths then differ by very little: stars 3.00 pixels wide are left alone until the broadest
image has stars wider than 3.08 pixels.

Each of the three measures the widths in its own way:

| Tool | $w$ and $F$ | What is blurred |
|---|---|---|
| PSF Matching | the median width of the stars of each channel, as [Star profiles](star-profiles.md) describes the width; $F$ is the largest of the three | each channel of an RGB image that is sharper than the broadest |
| Continuum Subtraction | the median width of the stars measured in the narrowband image and in each continuum image; $F$ is the largest of all | whole images, every channel with the same $\sigma$, before their backgrounds are measured |
| Astro Detective | the median width over the matched star pairs of the two images; the width in the comparison image is divided by the scale between the images | the image with the narrower stars |

In Continuum Subtraction the step is switched by **Match star sizes** (`match_star_sizes`). With
given weights, the standard deviations are read from `given_blur` and not measured. As with measured
widths, a value below 0.3 means no blur. A value above 100 is refused with a message.

## The height of a star after the blur

The blur keeps the light of a star and spreads it, so the peak becomes lower. A Gaussian of fixed
light has a peak proportional to one over its squared width:

$$
q = \frac{w^2}{F^2}
$$

Code: `engine/src/astro_detective.cpp`, function `broaden`.
Starbench's derivation: from the peak of a Gaussian of fixed light, taken before and after the
blur, whose widths are $w$ and $F$.

Astro Detective needs this to know how bright a star of the blurred image should appear in the
difference. Where the image was not blurred, the factor is 1.

## Image and reference on a coarse grid

Gradient Removal by Reference compares an image with a wide-field reference on a coarse working
grid. Both are averaged over cells, and structures about as large as a cell lose contrast there. The
blur makes both lose the same amount. It acts on the working copies only; the corrected image is
not blurred.

The width of the stars on this grid is measured without fitting a profile, as the second moment in a
box of 7 by 7 pixels around the brightest pixel:

$$
\sigma_T^2 = \text{median over the stars of } \frac{\sum v r^2}{2 \sum v}
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, function `star_sharpness`.
Starbench's choice: the code gives no reason for the moment, the median and the size of the box.

The reference gives $\sigma_R^2$ in the same way. A star counts if its peak lies more than 20 noise
widths above 0 in the layer that holds the stars, is the largest value of its box, and has no
second peak above half its height beside it. The blur is then:

$$
\sigma_k = \sqrt{\lvert \sigma_R^2 - \sigma_T^2 \rvert}
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, function `fitted_model_of`.
Source: [S2], in its simplest form: a single Gaussian as the kernel.

The one with the narrower stars is blurred, if $\sigma_k$ is above 0.25 pixels of the working grid.
This blur is not the process Gaussian Blur but a small one of its own (`blurred` in the same file):
its kernel ends at three standard deviations, rounded up to whole pixels, and pixels without a value
take no part.
Pixels near stars are left out of the cells, and this margin grows by $2\sigma_k$, rounded up, to
follow the wider stars.

A sky map without stars states its resolution in its header (`BMAJ` and `BMIN`). The image, its
stars removed, is then blurred to that resolution:

$$
\sigma_k = \frac{B}{2.3548 \thinspace g}
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, function `fitted_model_of`;
`engine/src/catalogue/sky_survey.cpp`, function `read_beam`.
Starbench's choice: the width of the image's own stars is not taken off, because they are far
narrower than the resolution of such a map.

With both keywords present, $B$ is the square root of their product; with `BMAJ` alone it is that
value. `BMIN` alone states no resolution. The keywords are in degrees. As above, nothing is blurred
if $\sigma_k$ is not above 0.25 pixels of the working grid.

## Limits

- Only the width is matched. Stars that are elongated, or whose wings are wider than those of a
  Gaussian, keep that shape, and a faint residual can stay around bright stars.
- One blur serves the whole image. Stars that grow towards the corners are matched on average only.
- The blur smooths the noise and fine detail of the sharper images as well.

## Edge cases

- PSF Matching stops with a message if a channel has fewer than three clean, unsaturated stars.
- Continuum Subtraction does not blur an image for which no width above 0 was measured, and limits
  a measured radius to 100 pixels.
- Astro Detective needs at least five isolated, unsaturated pairs of stars.
- Gradient Removal by Reference compares the two as they are if fewer than five single stars are
  found in either of them.
- Gaussian Blur leaves samples that are NaN or infinite as they are and fills none of them; they
  take no part in the blur of their neighbours.

## Accuracy

The widths, the standard deviations and the blur are computed on the CPU. How exact the process
Gaussian Blur is stands on [its page](../processes/gaussian_blur.md).

How well the widths agree afterwards depends on the stars. `app/tests/channel_matching_test.cpp`
matches channels with stars 2.6, 3.6 and 4.6 pixels wide: afterwards the median width of each is
within 0.15 pixels of 4.6, and the broadest channel is unchanged, bit for bit.
`tests/continuum_subtraction_test.cpp` checks $\sigma$ within 0.2 pixels for stars 3.0 and 4.5
pixels wide.

## Sources

- [S1] E. Schinnerer et al., "The Gas-Star Formation Cycle in Nearby Star-forming Galaxies. I.
  Assessment of Multi-scale Variations", ApJ 887 (2019) 49, section 2.2. Used for: blurring the
  sharper image to the width of the broader before the subtraction.
- [S2] C. Alard and R. H. Lupton, "A method for optimal image subtraction", ApJ 503 (1998), 325.
  Used for: the kernel that matches an image to its reference.
