<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Selection

This page is not written yet.

`star_selection` · Menu: Selection · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS star_selection -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Faintest star | `faintest` | Stars | real number from 2 to 100 sigma | `5` sigma | How far above the noise the peak of a star must stand to be found, in noise widths. Lower values find fainter stars; below about 4, spots of noise are taken for stars too. |
| Largest star | `largest` | Stars | whole number from 4 to 128 px | `16` px | Size in pixels up to which bright spots are looked at as stars. Spots of this size and larger count as extended objects; raise it for images with large stars (long focal length, poor seeing). |
| Growth | `growth` | Selection | real number from 0 to 4 | `0.5` | Widens the selection around each star by this fraction of the star's radius, so that larger, brighter stars get wider margins. 0 selects the stars as they were found. |
| Softness | `softness` | Selection | real number from 0 to 50 px | `3` px | Width of the soft edge around each star, in pixels: the selection falls from full to none over this distance. 0 gives hard edges. |
| Invert | `invert` | Selection | `true` or `false` | `false` | Selects everything except the stars, to protect them. |
| Compactness | `compactness` | Fine tuning | real number from 0 to 1 | `0.3` | How much of its light above the surroundings a spot must have in small structures to count as a star (0 to 1). Higher values leave out more galaxy cores and nebula knots, and also more of the largest stars; 0 takes every spot. |

<!-- END GENERATED PARAMETERS star_selection -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU star_selection -->

The process runs on the CPU only.

<!-- END GENERATED GPU star_selection -->

## From the command line and Python

## Sources

## See also
