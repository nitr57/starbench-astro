<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Balanced Stretch

`balanced_stretch` · Menu: Stretch · Linear data: yes · GPU: within 5e-7

Balanced Stretch gives a linear image a gentle first stretch with one curve for all channels. It finds
where the histogram of the sky begins, sets black a little below that point, and brings the sky to a
chosen brightness.

## When to use it

- You want a gentle first stretch and then go on with [Curves](curves.md) or other steps.
- Faint dust or outer nebulosity must not sink into black. Raise **Shadow reserve**.
- The colours of the image are calibrated and the balance of the channels is to stay. A colour cast
  of the background stays too. To make the background neutral with the stretch, use
  [Statistical Stretch](statistical_stretch.md) with each channel on its own.
- The brightest star of the image is far from white. The automatic white point then uses the whole
  range.
- To set the points yourself, use [Histogram Stretch](midtone_stretch.md).

## In the program

The upper plot shows the histogram of the image with the curve of all channels over it, the lower plot
the histogram of the result. There are no triangles to drag, because the points follow from the image
and the settings. The wheel zooms into the plot, and dragging the plot moves the part shown.

- **Whole range** switches between the whole histogram and the part zoomed into, **Log** counts on a
  logarithmic scale, and **Pointer** marks the pixel under the pointer in the image window.
- The line below says how many samples are clipped to black and to white. If the image cannot be
  stretched it reads "Cannot measure the sky. Check the image range." In the window of an adjustment
  layer whose input has its sky at or above white, it says that the image stays as it is.

Start with the defaults. Raise **Shadow reserve** if faint dust disappears into black, and lower
**Strength** to leave more room for later steps. Look at both ends of the histogram and at the preview
before you apply the stretch. The process also works as an adjustment layer.

The preview shows the image as Apply leaves it, without the display stretch. On a mask and in the
window of an adjustment layer, the display stretch stays as it is. Applying the stretch to the pixels
switches the display stretch of the window off, so that the image is not brightened twice. Undo
switches it on again.

## Parameters

<!-- BEGIN GENERATED PARAMETERS balanced_stretch -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Target median | `target_median` | real number from 0.01 to 0.5 | `0.2` | Sky brightness at full strength. Start at 0.20 and raise it to reveal fainter structure along with more background noise. |
| Strength | `strength` | real number from 0 to 1 | `1` | How far the black point, white point and sky level move towards their targets. At zero, values in the range from 0 to 1 stay unchanged. |
| Shadow reserve | `shadow_reserve` | real number from 0 to 1 | `0.1` | Extra room below the fitted black point as a fraction of its distance from the sky. Increase it to protect faint shadows or lower it for more contrast. |
| Automatic white point | `auto_white` | `true` or `false` | `true` | Use the brightest finite sample as white, with a minimum of twice the sky level. White stays at 1 if the sky is already the brightest value or the estimate reaches 1. Switch off to keep white at 1. |

<!-- END GENERATED PARAMETERS balanced_stretch -->

## Method

1. For each channel, the median of the finite samples above 0 is taken as the brightness of the sky.

   Code: `engine/src/processes/balanced_stretch.cpp`, function `measure_balanced_stretch`.

2. A straight line is fitted to the dark end of the channel's cumulative histogram, from the darkest
   0.1 % to the darkest 1 % of its samples. Where the line reaches 0 % is the foot, the place where the
   sky begins. In a channel of more than 1000 such samples, a single cold
   pixel does not set it.

   Code: `engine/src/processes/balanced_stretch.cpp`, functions `measure_tail` and `fitted_foot`.

3. All channels share the lowest foot and the mean of the medians. From these and the settings follow
   the black point, the white point and the brightness of the sky after the stretch.

   Code: `engine/src/processes/balanced_stretch.cpp`, function `balanced_stretch_curve`.

4. Every sample of every channel goes through the curve of Histogram Stretch with these points.

   Code: `engine/src/processes/midtone_transfer.h`, function `apply_transfers`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $M_c$ | median of the finite samples of channel $c$ above 0 |
| $n_c$ | number of these samples |
| $v_{(j)}$ | the sample of rank $j$ among them; rank 0 is the darkest |
| $i$ | number of a point of the fit, from 1 to 10; it stands for a share of $i/1000$ of the samples |
| $e_i$ | brightness at point $i$ |
| $\bar e$ | mean of the ten $e_i$ |
| $f_c$, $f$ | foot of channel $c$; the lowest foot of the channels |
| $n$ | number of channels with a finite sample above 0 |
| $M$ | brightness of the sky: the mean of the $M_c$ |
| $P$ | the brightest finite sample of all channels |
| $s$ | `strength` |
| $r$ | `shadow_reserve` |
| $t$ | `target_median` |
| $b$, $w$ | black point and white point |
| $w_1$ | white point at full strength |
| $T$ | brightness of the sky after the stretch |
| $x$ | the sky after black and white point |

### The foot of the histogram

The range from 0 to $M_c$ is divided into 16384 equal bins. The brightness at point $i$ is the lower
edge of the bin that holds the sample of the rank belonging to it:

$$
e_i = \frac{M_c}{16384} \left\lfloor \frac{16384 \thinspace v_{(j_i)}}{M_c} \right\rfloor, \qquad
j_i = \left\lfloor (n_c - 1) \frac{i}{1000} \right\rfloor
$$

Code: `engine/src/processes/balanced_stretch.cpp`, functions `measure_tail` and `fitted_foot`.
Starbench's choice: bins measured by the median stay fine enough on a very dark sky, and the first point
lies at 0.1 % so that a single cold pixel does not set black.

A sample equal to $M_c$ counts in the last bin.

The least-squares line through the points $(i, e_i)$ has its value at $i = 0$ at the foot. The mean of
the numbers $i$ is 5.5:

$$
f_c = \bar e - 5.5 \thinspace \frac{\sum_i (i - 5.5) \thinspace e_i}{\sum_i (i - 5.5)^2}
$$

Code: `engine/src/processes/balanced_stretch.cpp`, function `fitted_foot`.
Source: [S1] for the idea of a line fitted to the cumulative histogram; the interval and the points
of the fit are Starbench's choice: a single cold pixel is not to set black.

The result is kept between 0 and $e_1$. If all ten points lie in one bin there is no slope, and
$f_c = 0$ leaves the shadows open.

### Black point, white point and sky

The channels share

$$
f = \min_c f_c, \qquad M = \frac{1}{n} \sum_c M_c
$$

Code: `engine/src/processes/balanced_stretch.cpp`, function `measure_balanced_stretch`.
Starbench's choice: the code gives no reason.

Every channel gets the same curve, so a colour cast of the background stays. Because $f$ is the lowest
foot and the black point is never above it, black lies at or below the foot of every channel.

The black point lies below the foot by the reserve, a fraction of the distance from the foot to the
sky:

$$
b = s \cdot \max\left(0, f - r (M - f)\right)
$$

Code: `engine/src/processes/balanced_stretch.cpp`, function `balanced_stretch_curve`.
Starbench's choice: the reserve protects faint shadows.

The white point is 1, or lies at the brightest sample if `auto_white` is on:

$$
w_1 = \begin{cases}
\min\left(1, \max(2M, P)\right) & \text{automatic white point on and } P > M \cr
1 & \text{otherwise}
\end{cases}
\qquad w = 1 + s (w_1 - 1)
$$

Code: `engine/src/processes/balanced_stretch.cpp`, function `balanced_stretch_curve`.
Starbench's choice: the code gives no reason.

So white is never set below twice the brightness of the sky, or below 1 if that is less.

The sky is to come out at `target_median`, at a lower strength part of the way there:

$$
T = M + s (t - M)
$$

Code: `engine/src/processes/balanced_stretch.cpp`, function `balanced_stretch_curve`.
Source: [S1] for the target of the median; the strength is Starbench's choice: the code gives no reason.

The strength moves $b$, $w$ and $T$ in proportion from 0, 1 and $M$ to their values at full strength.

With $s = 1$ and a brightest sample between $2M$ and 1, this sample becomes white. Samples just below it
can become white too when the result is rounded to a 32-bit float. With $s = 0$, samples from 0 to 1 stay
as they are.

The sky then lies at

$$
x = \frac{M - b}{w - b}
$$

Code: `engine/src/processes/balanced_stretch.cpp`, function `balanced_stretch_curve`.
Source: [S2], through the type `MidtoneTransfer`.

The midtone that brings $x$ to $T$ and the curve are on the page [Midtone
transfer](../methods/midtone-transfer.md#the-midtone-for-a-target), where the target is called $t$.
If $T < x$ the stretch darkens, as with an image that was stretched before.

## Edge cases, NaN and colour

- NaN: is left out of the measurement and stays NaN. Infinite samples are left out as well; minus
  infinity becomes 0 and plus infinity 1.
- Values outside 0 to 1: samples at 0 and below, such as empty borders, are not measured. What lies
  outside the range from black to white is clipped, at strength 0 too. An image kept in data numbers
  (more than half of the finite samples of a channel above 1) is refused with a message, but an
  adjustment layer takes what lies below it as it is.
- No finite sample above 0, or a median at or above 1 in any channel: the process stops with a message,
  and the image stays as it was. As an adjustment layer it does not stop for a median at or above 1:
  it leaves the picture below it as it is, and says so.
- A constant image: the foot is 0 and white stays at 1, because the brightest sample equals the sky. At
  full strength every sample comes out at `target_median`.
- Few samples: in a channel with 1000 samples above 0 or fewer, the first point of the fit is the darkest
  sample itself, so a cold pixel can move the foot. With 100 or fewer, all points are this sample, and
  the foot is 0.
- Colour, alpha and further channels: every channel is measured and gets the same curve. A channel
  without a sample above 0 is left out of the measurement.
- Selection and mask: the whole image is measured. A selection mixes the stretched sample with the
  old one by its weight. With Layer › Edit Mask the process stretches the mask of the layer.

## GPU

<!-- BEGIN GENERATED GPU balanced_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU balanced_stretch -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when the
GPU device. Balanced Stretch has no fast variant, so previews and kept steps on a GPU device both use
the reference path. The image is always measured on the CPU; the device applies the curve. If the
midtone lies below $10^{-9}$ or above 0.9999, the CPU applies the curve too.

The bound is that of one midtone transfer in 32-bit floating point; see
[Accuracy](../methods/midtone-transfer.md#accuracy) on the method page.

## From the command line and Python

- `starbench-cli apply balanced_stretch input.xisf output.xisf --shadow-reserve 0.2`; see
  [Command line](../cli.md). A display function stored in the input is left out of the output,
  because it would brighten the result a second time.
- `starbench.balanced_stretch(image, shadow_reserve=0.2)`; see [Python](../python.md). The image is
  changed in place.

## Sources

- [S1] S. Dimant (darkarchon), "EZ Soft Stretch", Cloudy Nights, 24 July 2020, topic 719344, first
  post, <https://www.cloudynights.com/forums/topic/719344/>. Used for: the idea of fitting a line to
  the cumulative histogram to choose black, and of a target for the median. The fit, its safeguards,
  the linking of the channels and the settings are Starbench's own. See
  [Provenance](../provenance.md) for the idea from S. Dimant's EZ Soft Stretch.
- [S2] Siril documentation, "Image stretching", section "Midtone Transfer Function Transformation
  (MTF)", equations 1 and 2, <https://siril.readthedocs.io/en/stable/processing/stretching.html>.
  Used for: the curve with black and white point.

## See also

- [Midtone transfer](../methods/midtone-transfer.md), the curve and the midtone for a target
- [Auto Stretch](auto_stretch.md) and [Statistical Stretch](statistical_stretch.md), which set black by
  the noise of the sky
- [Histogram Stretch](midtone_stretch.md), the same curve set by hand
- [Curves](curves.md), for the fine work after the stretch
