<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Faint Stars

This page holds text moved from the former documentation and is not rewritten yet.

`faint_stars` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1356-1368 -->

### Protecting individual stars

After stretching, open Faint Stars and turn on **Mark stars** for a single layer. On the full
preview, green circles show lifted stars and dashed yellow circles mark stars at or above the
brightness limit. Click a misidentified galaxy or nebula knot to protect it (red minus), or
click again to restore it. Drag a rectangle or a freehand outline to protect a group.
Shift-click near a missed star to add it (blue plus). It must still have a compact profile,
enough contrast and a peak below the limit.

Right-click a mark to inspect the peak above the sky, the model gain and estimates of width
and eccentricity. Hide the marks to inspect the result. **Clear edits** restores automatic
detection. The process records the edits by pixel position and image dimensions. Only reuse
them where the same objects occupy the same pixels.

## Parameters

<!-- BEGIN GENERATED PARAMETERS faint_stars -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Amount | `amount` | | real number from 1 to 4 | `2` | How much to lift the faintest stars that stand clear of the noise. 2 about doubles their light and 1 leaves the image as it is. Very sharp and broad stars gain less. |
| Limit | `limit` | | real number from 0.0001 to 1 | `0.25` | The height above the local sky at which a star gains nothing itself, in image values. For a peak of 0.4 on a sky of 0.1 set 0.3. Lower it to lift only the faintest stars. |
| Detection threshold | `threshold` | Fine tuning | real number from 3 to 12 sigma | `5` sigma | How far the centre of a star must stand above its surroundings, in noise widths of that difference. Raise it to keep more noise out. Lower it to pick up fainter stars at the risk of lifting noise. |
| Result | `result` | | one of `image`, `stars` | `image` | The changed image or just the light added to it.<br>`image` (Image): The image with its faint stars lifted.<br>`stars` (Lifted stars): The light added to the stars on a black sky. |
| Star edits | `star_edits` | Fine tuning | text of at most 32000 bytes | empty | Protect or add individual stars on the preview. The image width and height precede a colon and comma-separated pixel indices, counted from zero in row order. Use - to protect, + to add or ! to protect an added star. Added stars still need a compact profile below the brightness limit.<br>Examples: `128x96:-4128,+8256` |

<!-- END GENERATED PARAMETERS faint_stars -->

## Method

<!-- MOVED FROM docs/architecture.md 551-653 -->

  - `faint_stars` lifts small stars after a stretch. On the brightness I1 (the mean of red,
    green and blue, the channel itself for mono; the first channel of two and the first three of
    more, whose other channels such as a transparency keep their values) it uses the same noise
    of neighbours, noise per starlet layer, factor f for noise that grows with the level and
    model S of compact sources as `multiscale_detail`. A centre is
    where the model's core weight is 1. Only centres with a complete disc of radius 5 pixels
    take part. Missing and infinite samples keep their bits. A measured noise of 0 (no
    differences outside areas without noise, or most of them 0 as for noise far below the steps
    of integer data) lifts nothing, at once and with the result Image or Lifted stars as
    otherwise. The image must lie in 0 to 1 (`assumes_unit_range`): `require_unit_range`
    refuses it when more than half of the finite samples of a channel lie above 1, except as
    an adjustment layer, which takes the composite below as it is.
    - The contrast C is the mean in the central 3 by 3 less that in the ring from 4 to 5
      pixels. For the weights w of this difference its variance is the sum over pairs i,j
      of w_i w_j times the covariance of the samples. The covariance is the sky variance
      times f squared at the centre times the product of the fitted correlations at the
      horizontal and vertical lags. Confidence rises from 0 to 1 from Detection threshold
      (default 5) to one noise width above it, in widths of C. All transitions here use
      3u² − 2u³ with u limited to 0 to 1.
    - A ridge falls away in only one direction. For each of four pairs of opposite sectors
      of the ring measure the contrast against that pair alone. Confidence falls from full to
      zero as the least of these falls from 0.75 C to 0.55 C. It also falls from full to zero
      as the mean of S at radius 3 rises from 0.40 to 0.55 of the peak. Small galaxies and
      compact knots can pass both checks. A broad star or a close companion can fail them.
    - A hot pixel keeps its light to itself. About the brightest sample of the central 3 by 3,
      the six neighbours left after setting aside the two brightest hold 1.2 to 1.3 of its
      height for a star of Gaussian width 0.7 pixels and nothing for a single pixel, a pair or
      a line of three. Confidence rises from 0 to 1 as this share rises from 0.5 to 0.9. Both
      are measured above a base of (1 − l) times the mean of the sky ring plus l times the mean
      of the 16 samples two steps from the brightest sample, l in 0 to 1 the share that gives
      the six the least variance under the fitted noise when the two set aside are the left and
      right neighbours (about 0.3 for white noise, 0.94 for noise blurred by 0.7 pixels, 1 from
      1 pixel; for other pairs set aside it leaves at most 0.2 per cent more variance than their
      own best share): noise that neighbours share lifts the samples two steps out with the six.
      Over the grid fields of seeds 1 to 20 of `tests/faint_stars_test.cpp`, 3840 pairs,
      diagonal pairs and lines of three of 15 noise widths for each noise, none got more than
      half a noise width of light on white noise, and 2, 3 and 1 on noise blurred by 0.5, 0.7 and
      1 pixel, up to 4.1 noise widths, all at one place of one field where the noise forms a lump
      (against the sky ring alone 35 and 117 did on noise blurred by 0.7 and 1 pixel, up to 13
      and 18); of 10 noise widths 8 did on white noise and 22, 19 and 12 on blurred noise, up to
      about 11. So such defects mostly stay, not always. Stars of 15 noise widths over seeds 1
      to 12 gained as against the sky ring alone from width 0.8, within 1.2 per cent at 0.7 and
      0.2 to 9 per cent less at 0.6. A star whose light lies in one or two
      pixels cannot be told from a defect: of equal light far above the noise, width 0.4 gains
      nothing centred on a pixel or between two and 2.07 times its light between four; width
      0.5 gains 1.36, 1.74 and 2.07; from 0.6 about 2.05 at each place.
    - Height h is the peak of S in the disc, raised if the observed peak above the ring is
      higher. Check also against the ring at twice the distances where complete, since wings
      can reach the first ring. Limit L is a height in image values, by default 0.25. For
      t = h/L below 1 map t to t (1 + (a − 1) (1 − t²)²) with a = min(Amount, 2). For
      Amount above 2 apply the same map again with a = Amount/2. Each map has a derivative
      of at least 0.2 and joins the identity with slope 1. The curve keeps the order of measured
      heights and never lifts a height past L. Noise and blends can change which heights
      are measured. At and above L the source's own gain is 1, but it keeps its window in the
      weights below (with an extra gain of 0), so that a fainter neighbour's gain stays off a
      bright star's surroundings as it does off a brighter source's below L, and the result
      does not jump when L crosses a height. A fainter centre whose window reaches it can still
      add a little there, as where one star is found at two centres on either side of L.
    - Give the source the resulting gain, with a weight equal to the product of the four
      confidences tapered from full at radius 2 s to zero at 5 s. The scale s is the Gaussian
      width that gives the mean of S at radius 3 relative to the height, at least 1 and at most
      2.8, so that the light within three widths of a star gains as its peak does (within 3.4
      per cent for widths 1 to 2.25 at Amount 2 and 4 over the three noise fields of the test of
      broad stars; the half width changes by at most 2.6 per cent at Amount 2 and 3.9 at Amount
      4). Beyond 2 pixels a
      sample of any window takes part only if it lies nearer the centre than every brighter
      local maximum of S (one no lower than its eight neighbours); a sample as near such a
      maximum as the centre is the maximum's. The maxima are sought out to twice the window's
      radius, the farthest one can lie and still be as near a sample of the window. A brighter
      maximum within a squared distance of 8 (about 2.8 pixels) counts as the centre's own, as
      the peak of S for a star in noise can lie off its centre: a brighter star or a defective
      pixel that close is lifted with the centre as one source, with the gain of the greater
      height and the confidence of the centre's checks. Beyond the
      disc a sample takes part only while S there stays within twice the star's own Gaussian.
      Share the extra gain between
      channels in proportion to their positive contrasts, scaled to mean 1. This keeps the
      colour of the star above its own sky without dividing by the brightness of a nearly
      black pixel. Where windows meet, take the weighted mean of these extra gains times
      the union of the windows (one minus the product of their complements). Centres within
      five pixels of a bright peak see its height too. Multiply S by the result and add it
      to the image without clipping, or return just this addition for Lifted stars.
    - The full preview reports these centres, including the ones at or above the limit.
      The overlay reads the height and model gain before blending and estimates FWHM and
      eccentricity from the second moments of S in the disc. Shift-click picks an additional
      centre below the chosen threshold if C exceeds three noise widths, C is at least 0.2 h
      and the same shape checks pass. The brightness limit still applies. Whether an edit counts
      does not depend on Detection threshold: an addition needs C of at least 0.2 h also where
      the centre passes the threshold (without it the centre stays as the detector finds it),
      and a protected centre that passes the checks of every source stays protected and listed
      at every threshold. Protecting a centre removes its contribution and multiplies the union
      of the other windows by one minus a plain disc about it (smooth_step((5 - d) / 3): full to
      2 pixels, zero at 5, whatever the star's width and without the checks that give a sample
      to a brighter maximum). Nothing is added within 2 pixels of it whichever source a sample
      belongs to, a sample 3 pixels out keeps 0.26 of what the other windows add, and from 5
      pixels out the result is unchanged.
      `star_edits` records the width and height followed by signed, zero-based pixel indices in
      row order. A different image size fails the check. The marks themselves stay in the view.
    - Amount 1 with Image keeps every sample and the flux calibration. All other settings
      change linearity and the flux scale. The full plane sets the noise and single pixels
      matter, so the CPU computes the whole image even for a preview. The tests in
      `tests/faint_stars_test.cpp` measure the lift, half width, colour, order, false peaks,
      changes on a nebula, hot pixels, broad stars, bright neighbours, borders, gaps and
      channel counts on made-up fields with white and correlated noise.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU faint_stars -->

The process runs on the CPU only.

<!-- END GENERATED GPU faint_stars -->

## From the command line and Python

## Sources

## See also
