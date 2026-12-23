<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Detail layer thresholds

Used by: [Wavelet Noise Reduction](../processes/wavelet_noise_reduction.md),
[Wavelet Sharpening](../processes/wavelet_sharpening.md),
[Multiscale Detail](../processes/multiscale_detail.md),
[Dark Structure Enhancement](../processes/dark_structure_enhancement.md),
[LRGB Combination](../processes/lrgb_combination.md),
[Detail-Preserving Stretch](../processes/detail_preserving_stretch.md),
[Faint Stars](../processes/faint_stars.md)

A threshold decides, layer by layer, which details of an image count as noise and which as
structure. The processes named above share the idea and the unit, noise widths of the layer, and
differ in what they do with the two parts.

## Symbols

| Symbol | Meaning |
|---|---|
| $j$ | number of a detail layer, counted from 0 for the finest |
| $w$ | coefficient: a sample of a detail layer, above 0 where the image is brighter than its surroundings at that size |
| $\sigma$ | noise of one sample of the plane, as a standard deviation |
| $e_j$ | noise factor of layer $j$, see [Starlet transform](starlet-transform.md) |
| $\sigma_j$ | noise of layer $j$, one noise width |
| $k_j$ | threshold of layer $j$ in noise widths |
| $t_j$ | threshold of layer $j$ in the units of the plane, at least 0 |
| $B(w)$ | the part of $w$ within the threshold, taken for noise |
| $A(w)$ | the part of $w$ beyond the threshold, taken for structure |
| $a$ | share of the noise that is removed, from 0 to 1 |
| $q$ | the parameter Colour strength (`colour_strength`) of Wavelet Noise Reduction |
| $a_q$ | share of the noise that is removed in the colour planes |
| $F$ | factor by which the noise at a sample exceeds that of the sky, at least 1 |
| $t_j(F)$ | threshold at a sample with the factor $F$ |

## The threshold

Thresholds are set in noise widths, not in brightness, so that one setting means the same in every
layer and in every image:

$$
t_j = k_j \sigma_j, \qquad \sigma_j = \sigma e_j
$$

Code: `engine/src/processes/wavelet_noise_reduction.cpp`, function `reduce_plane`;
`engine/src/processes/wavelet_sharpening.cpp`, function `sharpen_plane`;
`engine/src/processes/multiscale_detail.cpp`, function `change_of_plane`.
Source: [S2] for thresholds per layer from the noise of the layer.

If the noise is normally distributed, about 32 of 100 coefficients of pure noise lie beyond one
noise width, 5 beyond two and 0.3 beyond three. A threshold of 3 therefore catches almost all of the
noise. A higher one also takes faint structure for noise.

| Process | $k_j$ | Noise of the layer | What happens |
|---|---|---|---|
| Wavelet Noise Reduction | Strength times Falloff to the power $j$ (`strength`, `falloff`), in the colour planes times $q$ | $\sigma e_j$ | removes the share $a$ (`amount`) of $B(w)$, soft or hard as set in Shrinkage (`shrinkage`) |
| Wavelet Sharpening | Noise threshold (`noise_threshold`) | $\sigma e_j$ | adds $A(w)$, times Amount and Falloff to the power $j$ (`amount`, `falloff`) |
| Multiscale Detail, strengthening | the noise threshold of the scale (`scale_1_threshold` to `scale_128_threshold`) | $\sigma e_j(b)$ | adds $A(w)$, times the amount of the scale |
| Multiscale Detail, noise reduction | the same; the threshold is raised by $F$ | $\sigma e_j(b)$ | removes a share of $B(w)$ outside the cores of stars |
| Dark Structure Enhancement | Noise threshold (`noise_threshold`) | measured in the layer itself | deepens dark structure by the garrote |
| LRGB Combination, colour noise reduction | 3 in the protected layers (`protected_layers`), no threshold in the others | $\sigma e_j$ | removes what lies within the threshold, hard; without a threshold the whole layer |
| Detail-Preserving Stretch | 3 | $\sigma e_j$ | uses the size of $A(w)$ to recognise contrast |
| Faint Stars, Multiscale Detail for its star protection and noise reduction | 3 and 3.5; the threshold is raised by $F$ | $\sigma e_j(b)$ | finds stars, see [Compact sources](compact-sources.md) |

$\sigma$ is measured from the image. Wavelet Noise Reduction, Wavelet Sharpening and LRGB
Combination assume noise that is independent from pixel to pixel. Multiscale Detail and Faint Stars
also measure how far neighbouring pixels share their noise, and use $e_j(b)$ of the [starlet
transform](starlet-transform.md) for it. [Noise estimation](noise-estimation.md) describes both
measurements: [the first](noise-estimation.md#from-the-multiresolution-support) and [the
second](noise-estimation.md#from-neighbouring-samples). Detail-Preserving Stretch takes the noise of
the sky, which it measures together with the brightness of the sky. Dark Structure Enhancement
measures 1.4826 times the median absolute deviation of the layer,
[clipped](robust-statistics.md#clipped-median-and-noise) at three noise widths (`clipped_background`
in `engine/src/statistics.cpp`).

## Soft threshold

The soft threshold splits every coefficient in two. The part up to the threshold counts as noise,
the rest as structure:

$$
B(w) = \min(\max(w, -t_j), t_j), \qquad
A(w) = w - B(w) = \operatorname{sign}(w) \max(\lvert w \rvert - t_j, 0)
$$

Code: `engine/src/processes/wavelet_noise_reduction.cpp`, function `removed_part`;
`engine/src/processes/wavelet_sharpening.cpp`, function `sharpen_plane`;
`engine/src/processes/multiscale_detail.cpp`, function `change_of_plane`.
Source: [S3] for the soft threshold; adding only $A(w)$ when a layer is strengthened is Starbench's
choice: noise within the threshold is then not strengthened.

Both parts change gradually with $w$, so no edge appears where a coefficient crosses the threshold.
The price is that strong details lose $t_j$ as well when $B(w)$ is removed: the peaks of stars
become a little lower. Wavelet Noise Reduction therefore spares the surroundings of strong details,
and Multiscale Detail takes the stars out first; their pages describe how.

## Hard threshold

The hard threshold decides for the whole coefficient:

$$
B(w) = \begin{cases}
w & \lvert w \rvert \le t_j \cr
0 & \lvert w \rvert > t_j
\end{cases}
\qquad A(w) = w - B(w)
$$

Code: `engine/src/processes/wavelet_noise_reduction.cpp`, function `removed_part`;
`engine/src/processes/lrgb_combination.cpp`, function `reduce_chrominance`.
Source: [S1]; [S6] for the three noise widths of LRGB Combination.

Strong details keep their full height. A grain of noise that happens to exceed the threshold keeps
its full height too and stands alone on the smoothed background, which can look speckled.

In Wavelet Noise Reduction, take Soft for a smooth result, and Hard where strong details, such as
the peaks of bright stars, must keep their height.

## Garrote

Dark Structure Enhancement uses only what is darker than its surroundings, and shrinks it by a rule
between soft and hard:

$$
A(w) = \begin{cases}
w + \dfrac{t_j^2}{\lvert w \rvert} & w < -t_j \cr
0 & w \ge -t_j
\end{cases}
$$

Code: `engine/src/processes/dark_structure_enhancement.cpp`, function `darkening_of_plane`.
Source: [S4] and [S5]; using it for negative coefficients only is Starbench's choice: the process
is to darken and never to brighten.

At the threshold $A(w)$ is 0, so the effect sets in without a step. Far beyond it the second term
becomes small, and a strong dark lane keeps nearly its full depth.

## How much of the noise is removed

Removing only a share $a$ of $B(w)$ leaves some grain and looks more natural than a perfectly smooth
sky. In the colour planes Wavelet Noise Reduction adapts the share to the parameter Colour strength:

$$
a_q = \begin{cases}
a q & q < 1 \cr
1 - \dfrac{1 - a}{q} & q \ge 1
\end{cases}
$$

Code: `engine/src/processes/wavelet_fast.h`, function `wavelet_amount`.
Starbench's choice: from 1 on, $q$ divides the noise that is left, so that $a_q$ never exceeds 1;
below 1 it lowers the share. Both rows give $a$ at $q = 1$.

The same $q$ also multiplies the threshold of these planes. The [colour planes](opponent-colour.md)
and the brightness plane are treated separately when the parameter `colour` is set to brightness and
colour.

## Noise that grows with the light

In linear data a bright nebula has more noise than the sky. A threshold set for the sky would leave
grain in the nebula. Multiscale Detail, for its noise reduction and its star protection, and Faint
Stars therefore raise their thresholds at each sample:

$$
t_j(F) = k_j \sigma_j F, \qquad F \ge 1
$$

Code: `engine/src/processes/multiscale_detail.cpp`, function `change_of_plane`;
`engine/src/multiscale/compact_sources.cpp`, function `compact_source_model`;
`engine/src/multiscale/support_estimate.cpp`, function `support_estimate`.
Starbench's choice: the threshold keeps the same distance from the noise everywhere in the image.

$F$ is 1 on the sky and grows with the brightness around the sample. How it is fitted from the image
is described in [Noise estimation](noise-estimation.md#noise-that-grows-with-the-brightness). In a
stretched image $F$ stays near 1.

The strengthening in Multiscale Detail uses the threshold without $F$, so that a detail of a nebula
is strengthened as much as an equally strong one on the sky.

## Edge cases

- If no noise can be measured, $t_j$ is 0. Wavelet Noise Reduction then removes nothing, and Faint
  Stars lifts nothing. LRGB Combination removes nothing in the protected layers. Wavelet Sharpening
  and the strengthening in Multiscale Detail then treat every detail as structure, and Dark Structure
  Enhancement darkens wherever a coefficient is below 0.
- A threshold setting of 0 has the same effect in these three: the noise is strengthened or darkened
  too.
- Samples that are NaN or infinite take no part. Most processes leave them as they are. LRGB
  Combination sets the whole pixel to NaN; Detail-Preserving Stretch keeps NaN and turns infinite
  samples into 1 or 0.
- $F$ is 1 everywhere if the image does not allow a fit.

## Accuracy

The coefficients and thresholds are computed in double precision on the CPU. The search for stars in
Faint Stars and Multiscale Detail rounds each coefficient to a 32-bit float before it compares it.

The fast GPU variant of Wavelet Noise Reduction stays within 3e-4, that of Wavelet Sharpening within
1e-3. A few samples may differ by more. In Wavelet Noise Reduction they lie where a coefficient is
so close to its threshold that a rounding error decides on which side it falls; in Wavelet
Sharpening where the sharpened brightness of a colour image is almost 0. The other rules of this
page run on the CPU, except that of Detail-Preserving Stretch, whose kernel stays within 2e-5 for
the whole process. See [GPU exactness](gpu-exactness.md).

## Sources

- [S1] D. L. Donoho and I. M. Johnstone, "Ideal spatial adaptation by wavelet shrinkage", Biometrika
  81 (1994), 425-455. Used for: the hard threshold.
- [S2] J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer
  (2006), chapter 2. Used for: thresholds per layer from the noise of the layer.
- [S3] D. L. Donoho, "De-noising by soft-thresholding", IEEE Transactions on Information Theory 41
  (1995), 613-627. Used for: the soft threshold.
- [S4] L. Breiman, "Better subset regression using the nonnegative garrote", Technometrics 37
  (1995), 373-384. Used for: the garrote.
- [S5] H.-Y. Gao, "Wavelet shrinkage denoising using the non-negative garrote", Journal of
  Computational and Graphical Statistics 7 (1998), 469-488. Used for: the garrote as a threshold for
  coefficients.
- [S6] U.-L. Pen, "Application of wavelets to filtering of noisy data", Philosophical Transactions
  of the Royal Society A 357 (1999), 2561-2571, <https://arxiv.org/abs/astro-ph/9904170>. Used for:
  three noise widths as the threshold in the colour noise reduction of LRGB Combination.
