<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Methods

These pages hold mathematics that several processes or procedures share, so that it is described once, and
some that would be too long for the page of the one that uses it.
The page of a [process](../processes/README.md) or a [procedure](../procedures/README.md) explains its own
computation and links to the methods it uses. The page of a method lists under `Used by:` what uses it.

Under a formula stands the code that computes it, and then where the formula comes from:

- `Source: [S1]` means that the code cites the source with this number in the list Sources of the page.
- `Source: [S1], through` and a building block means that not this code cites the source, but a part it uses,
  which the line names.
- `Starbench's derivation:` means that the formula follows by algebra from one on the page or from a cited one.
- `Starbench's choice:` means that no source was found. The reason the code gives follows, or the words
  "the code gives no reason".

[Writing the documentation](../developer/documentation.md) and the
[process page template](../developer/templates/process.md#formulas-and-their-two-lines) define these lines.

## Statistics and fits

| Method | What it computes |
|---|---|
| [Robust statistics](robust-statistics.md) | A centre and a width of many values that a few outliers hardly change |
| [Noise estimation](noise-estimation.md) | The noise of an image, measured in spite of its stars, nebulae and gradients |
| [Least squares](least-squares.md) | The numbers of a model that bring it closest to the measurements, and their errors |
| [Robust line fit](robust-line-fit.md) | The straight line that most of the points follow |

## Scales and filters

| Method | What it computes |
|---|---|
| [Starlet transform](starlet-transform.md) | Layers of details of different sizes, and a smooth remainder |
| [Multiscale median](multiscale-median.md) | Such layers made with medians, so that stars do not leak into the larger ones |
| [Detail layer thresholds](detail-layer-thresholds.md) | Which details of a layer count as noise and which as structure |
| [Compact sources](compact-sources.md) | A picture of the stars and small bright knots alone |
| [Convolution and boundaries](convolution-and-boundaries.md) | Weighted sums of the surroundings of each pixel, also at the border and beside missing pixels |
| [Morphology](morphology.md) | The largest and the smallest value around each pixel |

## Brightness and colour

| Method | What it computes |
|---|---|
| [Value ranges](value-ranges.md) | Where samples outside 0 to 1 are kept and where they are limited |
| [Midtone transfer](midtone-transfer.md) | A smooth curve that moves one brightness to middle grey and keeps black and white |
| [Colour-preserving stretch](colour-preserving-stretch.md) | One factor for all channels of a pixel, so that a stretch keeps its colour |
| [Colour spaces](colour-spaces.md) | Brightness, hue, saturation and other numbers from red, green and blue, and back |
| [Opponent colour](opponent-colour.md) | One value for the brightness of a pixel and two for its colour |

## Layers and mixing

| Method | What it computes |
|---|---|
| [Blend modes](blend-modes.md) | What a layer makes of the layers below it |
| [Mixing and tone range](mixing-and-tone-range.md) | A mix of two images by a weight, and weights from the brightness of the pixels |
| [Removed part](removed-part.md) | The stars that a star removal took out, in a form that a blend mode puts back |

## Background

| Method | What it computes |
|---|---|
| [Sky background](sky-background.md) | The brightness of the empty sky, for a whole image or in the cells of a grid |
| [Background surfaces](background-surfaces.md) | A smooth surface through the sky, under stars, galaxies and nebulae |

## Stars

| Method | What it computes |
|---|---|
| [Star detection](star-detection.md) | The pixels that belong to stars, told apart from nebulae, galaxies and noise |
| [Star profiles](star-profiles.md) | The position, width, shape and light of a star |
| [Star matching](star-matching.md) | Which star of one frame is which star of the other, and the transformation between the frames |
| [PSF matching](psf-matching.md) | The blur that makes the stars of sharper images as wide as those of the broadest |

## Moving pixels

| Method | What it computes |
|---|---|
| [Geometric transforms](geometric-transforms.md) | The new place of each pixel when an image is cropped, turned, mirrored or scaled |
| [Interpolation](interpolation.md) | The value of an image between the centres of its pixels |
| [Compensated clamp](compensated-clamp.md) | The light that a limit against dark rings took from the stars, given back near by |
| [Distortion spline](distortion-spline.md) | A smooth correction for the bending of the image by the optics |
| [Channel alignment](channel-alignment.md) | The shift between the red, green and blue of a colour frame |

## Combining frames

| Method | What it computes |
|---|---|
| [Normalisation model](normalisation-model.md) | The numbers or the map that bring a frame to the level of a reference |
| [Frame weights](frame-weights.md) | How much a frame is worth compared with the others |
| [Pixel rejection](pixel-rejection.md) | Which samples of a pixel stand apart from the others and are left out |

## Sky and catalogue

| Method | What it computes |
|---|---|
| [World coordinates](world-coordinates.md) | Where on the sky each pixel looks |
| [Catalogue geometry](catalogue-geometry.md) | The tiles of the sky, the place of a star on a date, and how many stars to expect |

## Measured light

| Method | What it computes |
|---|---|
| [Aperture photometry](aperture-photometry.md) | The light of a star from the pixels in a circle around it |
| [Synthetic photometry](synthetic-photometry.md) | The brightness a star must have in the image, from its spectrum and the curves of filter and sensor |
| [Star colour temperature](star-colour-temperature.md) | The temperature of a star, and with it its light, from its colour index |
| [Flux scale](flux-scale.md) | How much light a sample value stands for |

## Mosaics

| Method | What it computes |
|---|---|
| [Mosaic placement](mosaic-placement.md) | Small corrections that bring the stars of overlapping fields together |
| [Seams](seams.md) | The line that decides from which of two fields each pixel comes |

## Annotation

| Method | What it computes |
|---|---|
| [Annotation layout](annotation-layout.md) | Which objects are marked, and a place for every label |
| [Poster labelling](poster-labelling.md) | Callouts in the margins whose lines do not cross |

## Computing

| Method | What it computes |
|---|---|
| [GPU exactness](gpu-exactness.md) | How far a result from a GPU device can differ from that of the CPU |
| [Small building blocks](small-building-blocks.md) | Rounding, a factor and an offset for each channel, and two changes of sky coordinates |
