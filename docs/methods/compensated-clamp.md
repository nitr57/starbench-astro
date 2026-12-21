<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Compensated clamp

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Registering frames

<!-- MOVED FROM docs/architecture.md 4704-4749 -->

- *The light the clamp changes* is given back (the compensated clamp, Starbench's own;
  `engine/src/sampling/clamped_light.h`, rule in `layer_transform.h`, "Ringing"). Next to a star
  narrower than about 1.6 pixels (FWHM) the clamp fills the kernel's negative lobes and so adds
  light, and it cuts the peaks of broader stars; a second pass gives the difference back to the
  result pixels within the reach (the kernel's support mapped into the result: 3 pixels each way for
  Lanczos-3 without scaling, 2 for bicubic, more where the result is enlarged, at most 16), by their
  height above the clamp's lower bound, so the light goes to and comes from the star's core and
  never from the sky at the bound. A row or column of the reach's box in which no pixel has a value
  (a hole across it, or pixels without a source along an edge) ends the box, so no light is taken
  across a hole from pixels whose samples the clamped kernel did not use. Cut light with nothing
  within the reach above the bound stays at its pixel, which keeps the unclamped value (the peak of
  a star whose nearest samples are equal under the ringing limit). Where less lies above the bound
  in all than the light to be taken, nothing is taken and the pixel keeps the clamped value, rather
  than going below the bound: where a star's core lies beyond the result's edge or in a hole, and
  in the interior wherever a pixel is lifted to its bound among pixels that all lie at or near
  theirs. The rule does not exclude the last, but none was found: on periodic patterns of periods 2
  to 10, binary and uniform noise at reductions by 1.3 to 4, Gaussian and Poisson noise, Gaussian
  stars and 500 σ stars on noise the sum of the result is the unclamped kernel's to rounding. A
  pixel from which light is taken ends at or above the lowest lower bound of the places that take
  it, which can lie below its own bound: the result lies within the range of the first pass less
  the light taken. Keeping every pixel at its own bound would take a plane of bounds as large as
  the result and leave made light untaken (0.01 to 0.06 % of the light of 500 σ stars of FWHM 1 to
  1.2), while the pixels that end below their own bound (0.1 to 1.6 % of them) lie little below
  it: on a real frame of 2048 × 2048 pixels shifted, turned and scaled, at most 1.1 times the noise
  for pixels whose bound lies near the sky (3.2 times on the flank of a star, 12 times the noise
  above the sky), next to 500 σ stars of FWHM 1 to 2 at most 0.17 times. Pixels without a source
  are NaN during the pass and take nothing. A sum beyond the largest float stops at it, so finite
  samples give a finite result. The pass is a gather in two steps, each summed in a fixed order, so
  the result is the same with any number of threads. It keeps the sum of every channel to rounding
  (the unclamped kernel's), the light of every star (a
  shift exactly, a turn or a scale within the aliasing of the kernel itself, half a per cent per
  star for a star of 1 pixel), a hot pixel's light and the ratios of colour channels, and adds no
  ring: next to a 500 σ star of FWHM 1.2 on noise the darkest pixels lie where the clamp put them
  (−1.58 σ with t = 0.3), and the light within 8 pixels is kept to 0.06 % (the plain clamp kept
  7.5 % more). Measured on Gaussian stars over sub-pixel shifts (`tests/clamped_light_test.cpp` and
  the measurements behind this section), with t = 0.3: peak against the plain clamp's 0.92 at FWHM
  1, 0.96 at 1.2, the same from 1.6 on (1 % higher at 2), the FWHM within 1 % of the plain clamp's;
  sky level unbiased (within 0.0003 σ, also on Poisson noise of mean 3, which the plain clamp raised
  by 0.003 to 0.004 σ) and noise estimate unchanged (within 0.1 %). Whole-pixel moves, flips and
  quarter turns still copy the samples bit for bit. Frames registered or reprojected before differ
  in star light: with the plain clamp a Gaussian star of 1 pixel kept on average 9 % more light than
  it had (−1 to +21 % per star), of 1.2 pixels 5 % (−2 to +14 %), of 1.6 pixels 0.5 % (−7 to +3 %),
  from 2 pixels on −0.4 % (down to −5 %); stars of Moffat profile (β = 4) less than half of that;
  only stars brighter than about 100 times the noise at the peak. Bicubic changed about half as
  much. The colour ratios of stars changed where the channels' seeing differs (red against green
  +3 % in a stack with 1.2, 1.5 and 1.9 pixels).

## Edge cases

## Accuracy

## Sources
