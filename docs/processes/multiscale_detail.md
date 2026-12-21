<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Multiscale Detail

This page is not written yet.

`multiscale_detail` · Menu: Noise and Detail · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS multiscale_detail -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Result | `result` | | one of `image`, `details` | `image` | The changed image (the default), or the details: what the settings change, around 0.<br>`image` (Image): The image with its scales changed.<br>`details` (Details): The sum of the changes of all scales, around 0, in every channel. |
| Layers | `layers` | | one of `median_wavelet`, `wavelet` | `median_wavelet` | How the image is split into scales. Median-wavelet keeps stars and bright cores out of the larger scales, so that a boost draws far weaker dark rings around them than Wavelet; Wavelet is faster, but strengthening its small scales draws dark rings around bright stars.<br>`median_wavelet` (Median-wavelet): Medians keep bright stars and cores out of smooth wavelet layers.<br>`wavelet` (Wavelet): Smooth wavelet layers alone: faster, and linear. |
| Colour | `colour` | | one of `each_channel`, `brightness`, `colour` | `each_channel` | How a colour image is treated. Each channel (the default) treats red, green and blue on their own. Brightness keeps their ratios in bright pixels and their differences near black. Colour changes only the colour, for colour noise, and leaves an image of one channel as it is. Images of two or more than three channels are treated channel by channel.<br>`each_channel` (Each channel): Treats red, green and blue each on its own.<br>`brightness` (Brightness): Changes red, green and blue by the same factor in bright pixels and by the same amount near black or when the result falls to black or below.<br>`colour` (Colour): Treats the colour and keeps the brightness of every pixel. |
| Protect stars | `protect_stars` | | `true` or `false` | `false` | Strengthens everything but the stars, which keep their light: without it, strengthening the scales of 1 and 2 pixels makes bright stars brighter. Off by default. |
| 1 px | `scale_1_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 2 px | `scale_2_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 4 px | `scale_4_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 8 px | `scale_8_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 16 px | `scale_16_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 32 px | `scale_32_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 64 px | `scale_64_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 128 px | `scale_128_amount` | Amount | real number from -1 to 5 | `0` | How the structure of this scale changes: above 0 the part of each detail that stands out of the noise threshold is strengthened (1 doubles it), below 0 the scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it. |
| 1 px | `scale_1_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 2 px | `scale_2_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 4 px | `scale_4_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 8 px | `scale_8_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 16 px | `scale_16_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 32 px | `scale_32_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 64 px | `scale_64_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 128 px | `scale_128_threshold` | Noise threshold | real number from 0 to 10 sigma | `0` sigma | The noise threshold of this scale, in noise widths of the scale, measured from the image: what lies within it counts as noise. A boost strengthens only what lies beyond it, against the noise of the sky, and a noise reduction removes what lies within it, raised where the light of a bright nebula makes more noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise. |
| 1 px | `scale_1_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 2 px | `scale_2_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 4 px | `scale_4_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 8 px | `scale_8_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 16 px | `scale_16_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 32 px | `scale_32_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 64 px | `scale_64_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |
| 128 px | `scale_128_reduction` | Noise reduction | real number from 0 to 1 | `0` | How much of the noise of this scale is removed: the share of what lies within the noise threshold, 1 all of it. Stars are kept out of it, so that they keep their light. Needs a noise threshold above 0; 0, the default, removes nothing. |

<!-- END GENERATED PARAMETERS multiscale_detail -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU multiscale_detail -->

The process runs on the CPU only.

<!-- END GENERATED GPU multiscale_detail -->

## From the command line and Python

## Sources

## See also
