<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Detail-Preserving Stretch

`detail_preserving_stretch` · Menu: Stretch · Linear data: yes · GPU: within 2e-5

Detail-Preserving Stretch turns a linear image into a finished picture in one step. It finds the sky
and brings it to the brightness you choose. Where the surroundings of a pixel are bright, it uses a
gentler curve, so that the core of a galaxy, a bright nebula and the stars keep more of their
structure instead of turning white.

## When to use it

- Your object has a very bright core and faint outer parts, and one curve cannot show both.
- You want a good result from a linear image with few settings, after the gradient is removed and
  the colours are calibrated.
- You want to keep the colours of the linear image. A colour cast of the sky is removed, but not one
  of the stars and objects. Calibrate the colours first.
- For the same curve everywhere, use [Statistical Stretch](statistical_stretch.md) or
  [Histogram Stretch](midtone_stretch.md).
- An image whose sky is already at Background target or above stays as it is, with a message. To
  compress the bright parts of a stretched image, use
  [Dynamic Range Compression](dynamic_range_compression.md).

## In the program

The window has the rows of the table below. Start with the default settings and change them in this
order:

1. **Background target** sets how bright the sky becomes. Higher values bring out faint parts and
   their noise.
2. **Highlight protection** sets how far bright areas are held back. With 0 the whole image gets one
   curve.
3. **Contrast recovery** gives areas of medium brightness, such as the disc of a galaxy, more of the
   contrast of the plain stretch.
4. **Scale separation** sets how far the process looks around a pixel. A larger value lets wider
   areas share one curve.

The process reports the sky, its noise, the black point and the midtone it found.

The preview shows the image as Apply leaves it, without the display stretch. On a mask and in the
window of an adjustment layer, the display stretch stays as it is. The preview computes the whole
image. Applying the stretch to the pixels switches the display stretch of the window off, so that
the image is not brightened twice. Undo switches it on again.

## Parameters

<!-- BEGIN GENERATED PARAMETERS detail_preserving_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Background target | `background_target` | | real number from 0.02 to 0.45 | `0.15` | Brightness the sky should have after the stretch, from 0 (black) to 1 (white). Around 0.15 gives a dark sky with the faint parts visible; higher values bring out the faintest parts together with their noise. |
| Shadow clipping | `shadow_clipping` | | real number from 0.5 to 10 sigma | `3` sigma | How far below the sky the black point lies, in noise widths of the sky. Smaller values make the stretch stronger: the faint parts just above the sky rise further and the background turns darker and harder, with more of its noise clipped to black. Larger values give a softer stretch. |
| Highlight protection | `highlight_protection` | | real number from 0 to 1 | `0.6` | How far the curve follows bright surroundings, so that bright cores and stars stay below white and keep their structure. 0 stretches every pixel with the same curve, as Histogram Stretch would; higher values compress bright areas more and bring out more inside them, at the cost of their brightness against the sky. |
| Contrast recovery | `contrast_recovery` | | real number from 0 to 1 | `0.5` | How much of the contrast of the plain stretch areas of medium brightness keep. 0 adapts them as much as the brightest; 1 leaves them closer to the plain stretch and adapts mainly the brightest parts, which gives more contrast between a galaxy's disc and the sky. Has no effect without Highlight protection. |
| Scale separation | `scale_separation` | | whole number from 3 to 7 layers | `5` layers | The largest scale at which the surroundings of a pixel are measured, in layers: layer n reaches structures of about 2^n pixels (5: 32 pixels). Larger values let wider areas share one curve, which keeps their contrast within them; smaller values adapt smaller areas on their own. |
| Colour saturation | `colour_saturation` | Colour | real number from 0 to 2 | `1` | For colour images: 1 keeps the colours of the linear image, which the stretch carries over unchanged; lower values move every pixel towards grey, higher values away from it. Mono images are not affected. |
| Neutral background | `neutral_background` | Colour | `true` or `false` | `true` | For colour images: lowers each channel by what its sky has more than the darkest channel's, so that the sky turns grey. Off keeps the colour of the sky. Mono images are not affected. |

<!-- END GENERATED PARAMETERS detail_preserving_stretch -->

`background_target` and `shadow_clipping` set the curve of the sky, and `highlight_protection`,
`contrast_recovery` and `scale_separation` how the curve changes with the surroundings. In a mono
image the two parameters of the section Colour have no effect.

## Method

1. **Neutral background.** In an image of two or more channels, each channel is lowered by what its
   sky has more than that of the darkest channel. The sky turns grey. The sky of a channel is the
   median of its samples above 0.

   Code: `engine/src/processes/detail_preserving_stretch.cpp`, function `adaptive_stretch_plan`.

2. **Brightness.** Each pixel gets one brightness: the sample itself in a mono image, the luminance
   with three channels, the mean with any other number.

   Code: `engine/src/processes/detail_preserving_stretch.cpp`, functions `brightness_kind`,
   `brightness_of` and `offset_brightness_plane`.

3. **Sky and black point.** The median of the brightness is the sky. Its noise is measured on the
   darker half, and the black point lies **Shadow clipping** (`shadow_clipping`) noise widths below
   the sky, but not below the darkest sample above 0.

   Code: `engine/src/processes/sky_measure.cpp`, functions `measure_sky` and `sky_black_point`.

4. **The curve of the sky.** It is the curve that brings the sky to Background target.

   Code: `engine/src/processes/detail_preserving_stretch.cpp`, function `adaptive_stretch_plan`.

5. **Surroundings.** For each pixel the process looks at smoother and smoother versions of the
   image. It stops at the size where a clearly brighter or darker structure begins, and takes the
   brightness up to there as that of the surroundings.

   Code: `engine/src/processes/detail_preserving_stretch.cpp`, functions `smooth_tile` and
   `select_scale`.

6. **Stretch.** Each pixel goes through a curve that is the gentler, the brighter its surroundings
   are. In the sky it is the curve of step 4.

   Code: `engine/src/processes/detail_preserving_stretch.cpp`, functions `semi_saturation` and
   `response`.

7. **Colour.** All channels of a pixel are multiplied by the factor by which its brightness changed.
   Colour saturation is applied, and a colour beyond white moves towards grey until it fits.

   Code: `engine/src/processes/detail_preserving_stretch.cpp`, function `finish_tile`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $v_c$, $o_c$ | a sample of channel $c$ and the offset taken from that channel |
| $q_c$ | median of the finite samples of channel $c$ above 0 |
| $Y$ | brightness of a pixel after the offsets |
| $b$ | black point |
| $w$ | noise width of the sky |
| $x$ | brightness after the black point |
| $x_s$, $w_s$ | the sky and its noise width after the black point |
| $B$ | Background target (`background_target`) |
| $h$ | Highlight protection (`highlight_protection`) |
| $r$ | Contrast recovery (`contrast_recovery`) |
| $L$ | Scale separation (`scale_separation`), in layers |
| $\sigma$ | semi-saturation, which sets how gentle the curve is |
| $\sigma_s$, $\sigma_0$ | its value for the sky, and for surroundings of brightness 0 |
| $a$ | knee: the brightness of the surroundings at which the adaptation has reached half of its full amount |
| $A$ | brightness of the surroundings of a pixel |
| $c_j$ | $x$ smoothed $j$ times |
| $\epsilon_j$ | [noise factor of the starlet layer](../methods/starlet-transform.md#the-noise-of-a-layer) $j$ |
| $d_j$, $u_j$ | difference of two smoothings beyond the noise, and the same relative to the brightness |
| $g_j$ | relative difference beyond which most of the pixel stops |
| $\rho_j$, $\pi_j$ | share that goes on past layer $j$, and share that reached it |
| $y$ | brightness after the stretch |

### Offsets, black point and sky

$$
o_c = q_c - \min_i q_i
$$

Code: `engine/src/processes/detail_preserving_stretch.cpp`, function `adaptive_stretch_plan`.
Starbench's choice: a subtraction removes an additive cast of the sky and keeps the data linear.

The offset is 0 when **Neutral background** (`neutral_background`) is off, and for a channel without
a sky or with one at 1 or above. The luminance is that of
[Colour-preserving stretch](../methods/colour-preserving-stretch.md#the-brightness). The sky, $w$ and
$b$ are measured on $Y$ as described in
[Sky background](../methods/sky-background.md#from-the-darker-half). If no noise is found, $b = 0$.

$$
x = \frac{Y - b}{1 - b}
$$

Code: `engine/src/processes/detail_preserving_stretch.cpp`, functions `adaptive_stretch_plan` and
`start_tile`.
Starbench's derivation: the straight line that takes $b$ to 0 and keeps 1.

$x_s$ is the median of $Y$ put through the same formula, and $w_s = w/(1 - b)$.

### The curve and the sky

$$
y = \frac{x(1 + \sigma)}{x + \sigma}
$$

Code: `engine/src/processes/detail_preserving_stretch.cpp`, function `response`.
Source: [S1] for $x/(x + \sigma)$; the factor $1 + \sigma$ is Starbench's choice: it keeps
white in place.

For a fixed $\sigma$ this is the midtone transfer with the midtone $\sigma/(1 + 2\sigma)$; see
[Midtone transfer](../methods/midtone-transfer.md#by-a-semi-saturation). Before it, $x$ is limited to
0 to 1. The sky lands on the target if

$$
\sigma_s = \frac{x_s(1 - B)}{B - x_s}
$$

Code: `engine/src/processes/detail_preserving_stretch.cpp`, function `adaptive_stretch_plan`.
Starbench's derivation: the curve with $x = x_s$ and $y = B$, solved for $\sigma$.

### The surroundings

The process looks for the largest area around a pixel that has no strong contrast in it. The
brighter that area is, the gentler the curve of the pixel.

$c_0 = x$, and each $c_{j+1}$ is $c_j$ smoothed with a wider filter, as in the
[starlet transform](../methods/starlet-transform.md#smoothing-step-by-step). For $j = 0$ to $L - 1$
the process asks whether the next smoothing brings in something new, beyond three widths of the
noise in that layer:

$$
d_j = \max\left(0, \lvert c_j - c_{j+1} \rvert - 3 w_s \epsilon_j\right), \qquad
u_j = \frac{d_j}{\max(0, \min(c_j, c_{j+1})) + x_s}
$$

$$
\rho_j = \exp\left(-\left(\frac{u_j}{g_j}\right)^2\right), \qquad
g_j = \begin{cases}
0.05 & c_{j+1} > c_j \cr
0.5 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/detail_preserving_stretch.cpp`, functions `thresholds_of` and
`select_scale`.
Source: [S3] for taking the largest scale without a strong contrast; the soft limit, the noise and
the two widths are Starbench's choice: noise must not stop the search, and a pixel of the sky beside
a star must not take in the star.

The share $\rho_j$ of the pixel goes on to the next size, and the rest stops:

$$
\pi_0 = 1, \qquad \pi_{j+1} = \pi_j \rho_j, \qquad
A = \max\left(0, \sum_{j=0}^{L-1} \pi_j (1 - \rho_j) c_j + \pi_L c_L\right)
$$

Code: `engine/src/processes/detail_preserving_stretch.cpp`, functions `select_scale` and
`finish_tile`.
Starbench's choice: the soft limit makes the choice of the size continuous.

A step towards brighter surroundings stops at a tenth of the difference that a step towards darker
ones needs. Without that, the sky around a star would get the gentle curve of the star and form a
dark ring. In empty sky the noise rarely stops the search, and $A$ is mostly the sky smoothed $L$
times. The result of a pixel depends on pixels up to $2(2^L - 1)$ away, 62 for the default of 5
layers.

### The curve of each pixel

$$
\sigma(A) = \sigma_0 + \frac{h A^2}{A + a}
$$

Code: `engine/src/processes/detail_preserving_stretch.cpp`, function `semi_saturation`.
Source: [S2] for a semi-saturation that follows the local light; the form with the knee $a$ is
Starbench's choice: below the knee the contrast of large areas stays that of the plain stretch.

$$
a = \frac{r(\sigma_s - h x_s)}{h}, \qquad
\sigma_0 = \sigma_s - \frac{h x_s^2}{x_s + a}
$$

Code: `engine/src/processes/detail_preserving_stretch.cpp`, function `adaptive_stretch_plan`.
Starbench's derivation: $\sigma_0$ follows from $\sigma(x_s) = \sigma_s$, so that the sky lands on
the target; $a$ is the largest knee, times $r$, for which smooth areas keep their order.

With $h = 0$ the knee is 0 and every pixel gets $\sigma_s$. Far above the knee $\sigma$ grows in
proportion to $h A$. At $A = a$ the added term has half of that value.

### Colour

Each channel after offset and black point is multiplied by $y/x$, with $x$ limited to 0 to 1.
Channels below 0 become 0. The formulas of the common factor, of **Colour saturation**
(`colour_saturation`) and of colours beyond white are in
[Colour-preserving stretch](../methods/colour-preserving-stretch.md#beyond-white-move-towards-grey).

### Limits

`tests/detail_preserving_stretch_test.cpp` compares the process with the plain stretch, Highlight
protection 0, on a made-up field of stars, a bright core and noise:

- Stars that the plain stretch does not burn out become a little wider, as their peaks are held
  back; the test allows up to a quarter. A bright star that the plain stretch turns into a disc
  stays narrower.
- A faint cloud keeps more than three quarters of its contrast.
- A faint ring, darker than the sky, can form 4 to 7 pixels from a star, because the finest layers
  take the outer light of the star for noise. With the default settings it is below 0.0025. With a
  high target or without Contrast recovery it reaches about 0.01.

## Edge cases, NaN and colour

- NaN and infinite samples: NaN stays NaN, plus infinity becomes 1 and minus infinity 0. A pixel
  with such a sample takes no part in the measurements or the smoothing. Its other samples are
  stretched each on its own, with the curve that its neighbours give.
- Values outside 0 to 1: below the black point is black. A pixel whose brightness is above 1 becomes
  white. An image kept in data numbers (more than half of the samples of a channel above 1) is
  refused with a message.
- Colour, alpha and further channels: with three channels the brightness is the luminance. With four
  or more it is the mean of all of them, an alpha channel included, and all get the same factor.
- An image whose sky lies at or above Background target after the black point is left as it is, with
  a message.
- An image without a sample above 0, or with a sky at 1 or above, is refused with a message.
- As an adjustment layer the process measures the picture below it, and measures it again when that
  changes. A picture whose sky is at 1 or above is then left as it is, with a message.
- Selection and mask: a selection mixes the stretched sample with the old one by its weight, and a
  pixel outside it keeps its bits. The measurements use the whole image in any case.

## GPU

<!-- BEGIN GENERATED GPU detail_preserving_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 2E-05 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU detail_preserving_stretch -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when
the GPU device. Detail-Preserving Stretch has no fast variant, so previews and kept steps on a GPU
device both use the reference path.

The offsets, the sky and the black point are always measured on the CPU. An image with a sample that
is NaN or infinite is computed on the CPU entirely, without a message.

## From the command line and Python

- `starbench-cli apply detail_preserving_stretch input.xisf output.xisf --background-target 0.2`;
  see [Command line](../cli.md). It prints what the process measured. A display function stored in
  the input is left out of the output, because it would brighten the result a second time.
- `starbench.detail_preserving_stretch(image, background_target=0.2)`; see [Python](../python.md).
  The image is changed in place.
- `starbench.detail_preserving_stretch_settings(image, background_target=0.2)` measures without
  changing the image and returns what it found, for example the sky, the black point and the
  midtone.
- For [assistants](../user/assistants.md), the tool `apply_process` of the MCP server returns the
  measured values as `measured_stretch`.

## Sources

- [S1] K. I. Naka and W. A. H. Rushton, J. Physiol. 185, 1966. Used for: the response with a
  semi-saturation.
- [S2] E. Reinhard and K. Devlin, "Dynamic range reduction inspired by photoreceptor physiology",
  IEEE Transactions on Visualization and Computer Graphics 11 (2005), 13-24. Used for: a
  semi-saturation that follows the local light.
- [S3] E. Reinhard, M. Stark, P. Shirley and J. Ferwerda, "Photographic tone reproduction for
  digital images", ACM Transactions on Graphics 21 (2002), 267-276. Used for: the search for the
  size of the surroundings.

The sources of the luminance, the common factor, the starlet transform and the sky measurement are
on the method pages linked above.

Sources: besides the papers in the
file, read as well, nothing taken: J. Conejero, "MultiscaleAdaptiveStretch Released", PixInsight
Development (Pleiades Astrophoto), 30 December 2025,
https://pixinsight.net/dev/index.php?articles/multiscaleadaptivestretch-released.7/; V. Peris,
"The MultiscaleAdaptiveStretch Tool", same site, 30 December 2025,
https://pixinsight.net/dev/index.php?articles/the-multiscaleadaptivestretch-tool.6/; V. Peris,
"MultiscaleAdaptiveStretch Version 1.1 Released", same site, 27 January 2026,
[release notes][mas-release].

[mas-release]: https://pixinsight.net/dev/index.php?articles/multiscaleadaptivestretch-version-1-1-released.11/

## See also

- [Midtone transfer](../methods/midtone-transfer.md), the curve with one midtone
- [Colour-preserving stretch](../methods/colour-preserving-stretch.md), how the colours are kept
- [Sky background](../methods/sky-background.md), how sky and black point are measured
- [Masked Stretch](masked_stretch.md), another way to keep stars from burning out
- [Dynamic Range Compression](dynamic_range_compression.md), for an image already stretched
