<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Unsharp Mask

This page is not written yet.

`unsharp_mask` · Menu: Noise and Detail · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS unsharp_mask -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Radius | `radius` | real number from 0.3 to 50 px | `1.5` px | The standard deviation (sigma) of the blur, in pixels: details of about this size and smaller are sharpened. |
| Amount | `amount` | real number from 0.05 to 5 | `0.5` | How much of the difference to the blurred copy is added: 0.5 (the default) is moderate, 1 doubles the fine detail. |
| Threshold | `threshold` | real number from 0 to 0.5 | `0` | Differences smaller than this, in the units of the image (0 to 1), are not sharpened, and larger ones only by what exceeds it. 0 (the default) sharpens everything, noise included. |
| Colour | `colour` | one of `each_channel`, `brightness` | `each_channel` | How a colour image is sharpened. Each channel (the default) sharpens red, green and blue on their own, so that the details keep their colour. Brightness only keeps the ratios of the channels in bright pixels and their differences near black to avoid amplifying colour noise. On a linear image the faint rim of a coloured star therefore keeps the star's colour where it should take that of the sky, wherever the rim lies six or more widths of the sky noise above black and its sharpened brightness stays above black. Mono images and images with other than three channels are always sharpened channel by channel.<br>`each_channel` (Each channel): Sharpens red, green and blue each on its own.<br>`brightness` (Brightness only): Changes red, green and blue by the same factor in bright pixels and by the same amount near black or when the result falls to black or below. |
| Deringing | `deringing` | real number from 0 to 1 | `0` | How much of the dark ring around stars and other small bright objects is prevented: the part of the darkening that the bright object itself causes. 1 prevents it, 0 (the default) lets it go. Dark lanes and the edges of larger structures are sharpened either way, except right beside a bright object. |
| Star protection | `star_protection` | real number from 0 to 1 | `0` | How much stars are kept as they are: bright compact objects that make up most of their pixels' value are left unsharpened, so their cores do not brighten or grow, while fainter detail is sharpened as before. 0 (the default) sharpens stars as well; 1 holds them almost unchanged: their peaks rise by at most a few percent and no pixel turns white, though at large radii a wide star on bright nebula can still gain up to a tenth in flux or lose some of its core. Bright compact nebula detail, such as bright knots and filaments on dark sky, and the cores of galaxies are held like stars. |

<!-- END GENERATED PARAMETERS unsharp_mask -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU unsharp_mask -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.0001 in every finite sample, except near values that lie within rounding of a threshold and may be decided the other way; the tests allow this for a fraction of 1E-05 of the samples of their images. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU unsharp_mask -->

## From the command line and Python

## Sources

## See also
