<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Field Illumination

Field Illumination measures how evenly an image is lit. It tells you how much darker the corners are
than the centre, where the falloff is centred, whether the background slopes to one side, and where
dust casts a shadow. For an image that was divided by a flat it also tests whether the flat corrected
too much or too little. It only measures; your image stays as it is.

## When to use it

- To judge a master flat: how strong the falloff of your optics is, and how much dust is on the sensor.
- To check a calibrated frame: do the corners stay dark or turn bright after the flat?
- To see whether an uneven background comes from the optics or from the sky. A falloff calls for a
  flat, a slope for [Gradient Removal](../processes/gradient_removal.md).
- To compare the colours of a colour camera or the channels of an image.
- Test the correction on one calibrated frame rather than on a stack where you can. The test needs the
  image in the pixel grid of the flat, which cropping and registration change.

It cannot judge an image whose centre is covered by a nebula or galaxy, and it says so.

## In the program

Process › Information › Field Illumination opens a window for the active image, or for one that you
choose under Image. It measures again whenever you change a setting.

| Setting | Meaning |
|---|---|
| Situation | What the image is: read from the header, or your choice of light frame, flat, flat-corrected image or stack |
| Bias or dark | An open image that is subtracted first. A light frame needs it, or a header that says an offset was subtracted. Not available for a stack |
| Flat | The master flat for the test of the correction: looked for, none, one of the files that the search found, or an open image |

The page **Map** shows the smooth background in per cent of the centre, with contour lines, the centre
of the falloff as a cross with an ellipse of two standard errors, and dust shadows as rings. The page
**Profiles** shows the background along the radius and along both diagonals. Beside them stand the
figures, the background of 3 × 3 tiles and a verdict in words.

**New Background** opens the smooth background as a new image. **New Flattened** opens the image
divided by it.

What the words mean:

| Falloff, also if the corners are brighter | Word |
|---|---|
| below 2 % | even |
| 2 % to below 10 % | slight |
| 10 % to below 25 % | marked |
| 25 % and more | strong |

Below 2 % a falloff hides in the gradients of the sky; above 25 % the corners lose more than a quarter
of their light.

Code: `engine/src/illumination/illumination.cpp`, function `illumination_strength`.

## What the image is

The header tells the situation, unless you choose it:

- **Flat:** IMAGETYP names a flat, but not a dark for flats.
- **Stack:** a keyword counts the frames (NCOMBINE, STACKCNT, NSTACK or SNAPSHOT above 1), STACKED is
  true, IMAGETYP names a stack or a master light, or HISTORY names Integration, Drizzle Integration or
  Join Fields. A master bias or dark is not taken for a stack.
- **Flat-corrected image:** HISTORY or CALSTAT says that the frame was divided by a flat.
- **Light frame:** everything else.

What follows from it:

- **A light frame or flat whose offset is not removed** gives only a lower bound of the falloff, because
  the offset of the camera is the same everywhere and hides a part of it. Lights divided by such a flat
  stay under-corrected. The verdict says so. An offset counts as removed if you give a bias or dark, or if
  the header says one was subtracted.
- **A stack** is measured as it is, and a bias is refused. Its header rarely says whether the frames
  were divided by a flat. Its zero point is not known either, which changes the falloff in per cent but
  not its shape or centre. Rejection and normalisation make the stated errors lower limits. After Local
  Normalisation the falloff is that of the reference, not that of the frames. Dithering blurs dust
  shadows. Frames turned against each other, as by a meridian flip, move the centre of the falloff
  towards the middle, and the test of the correction does not hold for them.
- **A mosaic** of Join Fields has a falloff around the centre of each field. The verdict names no falloff,
  centre, dust or error of the correction; only the map and the tiles mean something. The window and
  the command line show a dash for falloff, corners, centre, slope and colours. The profiles are still
  shown, and Python returns the figures beside `judged` as `False`: do not use them.

Code: `engine/src/illumination/illumination_text.cpp`, function `read_illumination_header`.

## Finding the flat

With Flat set to look for it, the program searches for the master flat of a flat-corrected image, and
of a stack whose header names a flat or says that one was used. It never picks one of several flats that
fit, and it says where a flat came from.

1. It looks into the folder of the image, its subfolders `masters`, `master`,
   `master_calibration_files`, `calibration`, `calib`, `flats`, `flat` and `process` in any case of
   letters, then into the folder above and its subfolders of these names. It goes no deeper and follows
   no links.
2. The file that HISTORY names comes first. Only its name counts, not its folder.
3. If that file is not there or does not fit, the program looks at files with "flat" in their name that
   are masters by their header or name.
4. A flat fits if it has the width, height and channels of the image and, where both headers say, the
   same binning, camera and filter. If it has an IMAGETYP, that must name a flat.
5. A single fit is taken if HISTORY names it or names none. Otherwise the ones that fit are listed for
   you to choose from.

A folder with more than 1000 entries is passed over, and the search reads at most 32 headers; if
more would have to be read, it takes nothing.

Code: `engine/src/illumination/illumination_files.cpp`, function `find_illumination_flat`.

## Method

1. Divide the image into cells and measure the background of each (`measure_cells`).
2. Lay a smooth surface through the cells and mark cells with objects (`smooth_background`).
3. Fit the falloff and a slope to the cells (`fit_part`, `fit_falloff`).
4. Check whether an object covers the centre (`centre_covered`) and whether a corner or side is
   brighter than the falloff explains (`local_excess`). If one is, fit again without it
   (`fit_without_patches`).
5. Compute the tiles and profiles (`tiles_and_profiles`).
6. Look for dust shadows on a finer grid (`fine_ratios`, `find_dust`).
7. With a flat, test the correction (`correction_test`).
8. Write the findings and the verdict (`write_illumination_findings`).

Code: `engine/src/illumination/illumination.cpp`, function `inspect_illumination`, which calls the others.

## Mathematics

| Symbol | Meaning |
|---|---|
| $W$, $H$ | Width and height of the image in pixels |
| $h$ | Half the diagonal of the image in pixels |
| $u$, $v$ | Position from the centre of the image in half diagonals; $u$ to the right, $v$ downwards |
| $M(u, v)$ | Background that the model gives at a position |
| $s$ | Level of the background |
| $g_x$, $g_y$ | Slope to the right and downwards |
| $p$, $q$ | Centre of the falloff in half diagonals |
| $r$ | Distance from the centre of the falloff in half diagonals |
| $a_2$, $a_4$ | Shape of the falloff |
| $D$ | Falloff: the mean share of light that the corners lack |
| $t$ | Slope from the darkest to the brightest corner |
| $\sigma$ | Robust scatter of the cells about the model |
| $F$ | Level of the flat in a cell, over the median of its cells |
| $C$ | Background of the corrected image in a cell, over the median of the cells tested |
| $A$, $B$ | Level of the sky and share of the error in the test of the correction |
| $E$ | Error of the correction at the dimmest part of the flat |

### Cells and smooth background

The cells and their levels are those of Gradient Removal: see
[Sky background](../methods/sky-background.md#in-the-cells-of-a-grid). The longer side has `cells`
cells, 48 at first, each at least 8 pixels wide. `tolerance`, 2.5 at first, is the limit of the clipping
there. A bias or dark is subtracted from every sample first. In a stack, samples of exactly 0 count as
missing.

Each channel is measured on its own. In a raw frame of a colour camera the four places of the colour
filter array (red, two greens, blue) are measured on their own. The figures for the image as a whole
come from the mean of these parts, each divided by its median.

The smooth background is [the flexible surface](../methods/background-surfaces.md#the-flexible-surface)
of Gradient Removal at fixed settings. The map shows it in per cent of its value at the centre.

Positions count from the centre, so that the corners lie at the distance 1:

$$h = \tfrac{1}{2} \sqrt{W^2 + H^2}, \qquad u = \frac{x - W / 2}{h}, \qquad v = \frac{y - H / 2}{h}$$

Code: `engine/src/illumination/illumination.cpp`, functions `make_grid`, `measure_cells`,
`combined_cells` and `smooth_background`.
Source: [S1].

### The falloff

$$M(u, v) = s \left(1 + g_x u + g_y v\right) \left(1 + a_2 r^2 + a_4 r^4\right), \qquad
r^2 = (u - p)^2 + (v - q)^2$$

Code: `engine/src/illumination/illumination_fit.cpp`, functions `falloff_model` and `radial`.
Source: [S1].

The source has the even polynomial in $r$, with a term $r^6$ and the centre fixed at the centre of the
image. Three things are Starbench's own:

- The centre is free, because a tilted or shifted camera moves it.
- The term $r^6$ is left out. The cells of one image fix it poorly.
- The plane takes up a gradient of the sky or of the light source, which would otherwise look like a
  falloff that is off centre.

The model is fitted by damped least squares: see [Least
squares](../methods/least-squares.md#models-that-are-not-a-sum). The
[prior](../methods/least-squares.md#priors) on $p$ and $q$ has a standard deviation of 1, so the
centre is nearly free. It holds a centre that a weak falloff hardly fixes. After each fit, cells are
left out whose residual lies more than $3 \sigma$ from the median, and the fit is repeated, up to 10
fits in all. $\sigma$ is 1.4826 times the [median absolute
deviation](../methods/robust-statistics.md#median-absolute-deviation) of the residuals. At least 21
cells are needed.

Code: `engine/src/illumination/illumination_fit.cpp`, functions `fit_falloff`, `levenberg_marquardt`
and `robust_scatter`.
Source: [S2] for the damped step; the damping by the diagonal of the matrix in factors of 10 is Starbench's
choice: a simpler rule than the gain ratio of the source.

### The figures

With the four corners at $(u_k, v_k)$, the falloff is

$$D = \frac{1}{4} \sum_{k=1}^{4} \left(1 - \frac{M(u_k, v_k)}{M(0, 0)}\right)$$

and in magnitudes $-2.5 \log_{10}(1 - D)$. The slope compares the plane alone at the corners:

$$t = \frac{\max_k (1 + g_x u_k + g_y v_k)}{\min_k (1 + g_x u_k + g_y v_k)} - 1$$

Code: `engine/src/illumination/illumination.cpp`, function `figures_of`;
`engine/src/illumination/illumination_text.cpp`, function `magnitudes`.
Starbench's choice: in the mean of the four corners the slope cancels to first order. For $t$ the code
gives no reason. $t$ has no value if the plane is not above 0 at every corner.

Each figure has a standard error from the squared residuals of the cells used, not from $\sigma$
(their sum over the number of cells less the 7 parameters), and the covariance of the fit, carried
over by the derivatives of the figure. It takes the cells as independent of each other. Where the
model does not follow the shape exactly, neighbouring cells err together and the stated errors are
too small.

When something is named:

| Finding | Named if |
|---|---|
| Centre of the falloff | $D$ is at least 3 % and the error of the centre at most $0.1 h$ |
| Slope | $t$ is at least 1 % and at least 3 standard errors |
| Colours that fall off differently | the falloffs differ by at least 2 % and by at least $3 \sqrt{2}$ times the largest error |
| Brighter corner or side | its cells lie more than 1 % and 4 standard errors above the model, or 15 % of them or more were left out as too bright and lie that far above |

A shifted centre and a slope look nearly alike in one image. If the image is not a flat and $t$ is
at least 1 %, 3 standard errors and half of $\lvert D \rvert$, the centre is therefore not named,
and the slope comes from a second fit whose centre is held close to the centre of the image, by a
prior with a standard deviation of 0.01.

Code: `engine/src/illumination/illumination.cpp`, functions `figures_of`, `fit_part` and
`local_excess`; `engine/src/illumination/illumination_text.cpp`, function `falloff_findings`.
Starbench's choice: half of $D$ was set from synthetic light frames with a gradient or a glow in one
corner, says the comment of the code. For the limits in the table it gives no reason.

### An object over the centre

The falloff is not judged if an object covers the centre. That is so if a quarter or more of the cells
within a third of the half diagonal have no level, hold an object or were left out of the fit. It is
also so if these cells lie more than 1 % and 3 standard errors above a model fitted only to the cells
beyond half the half diagonal. A flat is not tested for it, because it holds no objects. The verdict says
that the falloff cannot be judged, and its figures are a dash; the profiles are still shown, but do not
use them.

Code: `engine/src/illumination/illumination.cpp`, function `centre_covered`.
Starbench's choice: a falloff of the optics is smooth, and on the flats and synthetic frames of the tests
the outer cells predict the centre within a fraction of a per cent, hence the 1 %. For the quarter, the
third and the half the code gives no reason.

### Dust shadows

A finer grid has up to 128 cells along the longer side. The level of each cell is divided by the smooth
background, and the median of the cells around it, up to 7 cells away, is taken off. A shadow is a
group of neighbouring cells below $-L$ with at least one below $-2 L$, where

$$L = \max\left(2.5 \times 1.4826 \times \mathrm{median} \lvert w \rvert, 0.0015\right)$$

and $w$ stands for the values of all cells of this grid. The group must have at least 3 cells, fill at
least 30 % of the box around it, be at most 3 times as long as wide, not touch the edge of the image and be
no wider than a fifth of the longer side. Its depth is that of its deepest cell.

Code: `engine/src/illumination/illumination.cpp`, functions `fine_ratios`, `dust_limit_of` and
`find_dust`.
Starbench's choice: the limits were set on synthetic flats with rings of 0.5 to 3 % depth and on real
master flats, says the comment of the code.

### Test of the correction

If the flat was right, the corrected image holds only the sky. If an offset $e$ was left in the light
frame, dividing by the flat gives

$$\frac{S F + e}{F} = S + \frac{e}{F}$$

for a sky $S$: the error follows the shape of $1 / F$. The test therefore looks for that shape:

$$C = A + B \left(\frac{1}{F} - 1\right) + A \left(g_x u + g_y v\right), \qquad
E = \frac{B}{A} \left(\frac{1}{F} - 1\right)_{99}$$

The slope is the sky's. The index 99 means the 99th percentile over the cells used, the dimmest part of
the flat.

Code: `engine/src/illumination/illumination_fit.cpp`, function `fit_correction`;
`engine/src/illumination/illumination.cpp`, function `correction_test`.
Starbench's derivation: from the division of a frame with an offset, as above.

- $E > 0$: too bright where the flat is dim, over-corrected. A bias or dark may be missing.
- $E < 0$: too dark there, under-corrected. The flat may hold an offset of its own.
- An error is named from 0.5 % and 3 standard errors on. $B$ in units of the image is the offset that
  would explain it.
- A flat of another filter, focus or rotation can look the same in both directions.

The test is refused, with the reason, if flat and image differ in size or channels, if the flat lifts
its dimmest part by less than 1 %, if too few cells look like sky, or if $1 / F - 1$ is so close to a
plane (correlation above 0.95) that it cannot be told from a slope of the sky. If an object covers the
centre, only cells beyond half the half diagonal are used, and the verdict calls the result uncertain.

For a single image, the dust shadows of the flat are looked for in the image. Those still dark mean that
the dust moved. Those that are bright now mean an over-correction there, or that the dust moved.

### Background and flattened image

New Background carries the smooth background to every pixel as Gradient Removal does: see
[From the cells to the pixels](../methods/background-surfaces.md#from-the-cells-to-the-pixels). New
Flattened subtracts the offset, if one is given, and divides by that background over its value at the
centre.

Code: `engine/src/illumination/illumination.cpp`, functions `background_image`,
`illumination_background` and `illumination_flattened`.
Starbench's choice: the code gives no reason.

## Edge cases, NaN and colour

- **NaN and infinite samples** are left out of the cells. A cell with fewer than half its pixels left
  has no level.
- **Small images.** With fewer than 4 columns or rows of cells the report says that the image is too
  small.
- **Flats.** A flat that is close to saturation (90 % or more) or very dim (10 % or less) is named.
- **Flattening.** If the background at the centre is not positive and finite, New Flattened stops with a
  message. Pixels where the background is not positive become NaN, and their number is reported.
- **Colour.** The channels, or the places of a colour filter array, have their own figures beside the
  common ones. `--no-cfa` measures a raw colour frame as one part.
- **GPU.** Everything runs on the CPU. The report and the images made with it do not depend on the
  number of threads (`tests/illumination_test.cpp`).
- **How exact it is.** On synthetic flats the falloff lies within 3 of its stated errors or 0.3
  percentage points of the true one, 0.4 for the places of a colour filter array, and on synthetic light
  frames 1 (`tests/illumination_test.cpp`). Numbers for real images depend on the sky.

## From the command line and Python

- `starbench-cli illumination input.xisf` prints the report. `--situation`, `--flat`, `--bias` or
  `--dark`, `--cells`, `--tolerance` and `--no-dust` are the settings; `--background` and `--flattened`
  write the two images. See [Command line](../cli.md).
- `starbench.inspect_illumination("input.xisf", flat="master_flat.xisf")` returns the report as a
  dictionary, with `images=True` also both images. The flat is looked for only if the image is given as
  a path. See [Python](../python.md).
- `cells` can be 16 to 128 and `tolerance` 2 to 10. The window has no fields for them.

## Sources

- [S1] Goldman and Chen, 2005, section 3. Used for: the even polynomial of the falloff and distances that
  are 1 at the corners.
- [S2] Madsen, Nielsen and Tingleff, 2004, section 3.2. Used for: the damped steps of the fit.

In full, with the sources of the keywords of stacks and of the folders searched:

**Sources.** D. B. Goldman and J.-H. Chen, "Vignette and exposure calibration and compensation",
ICCV 2005, 899-906, section 3 (the even polynomial of the falloff, corners at r = 1);
K. Madsen, H. B. Nielsen and O. Tingleff, "Methods for non-linear least squares problems", 2nd
ed., IMM, Technical University of Denmark, 2004, section 3.2 (the damped Gauss-Newton step).
For stacks and the search (no code taken): IRAF, imcombine (iraf.readthedocs.io; NCOMBINE);
Siril (the Free-Astro team, GPL-3.0-or-later, https://gitlab.com/free-astro/siril),
`src/io/fits_keywords.c` (STACKCNT), `src/stacking/stacking.c` (the HISTORY of a stack),
`src/core/preprocess.c` (the HISTORY of calibration), and its preprocessing scripts
(`scripts/*.ssf`, the folders masters and process); Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
https://github.com/setiastro/setiastrosuitepro), `stacking_suite.py` (IMAGETYP, STACKED, NSTACK,
the choice of a master flat, the folder Master_Calibration_Files); and the published FITS keyword
list of another implementation (SNAPSHOT, CALSTAT).

Where the marks in the header come from:

- `inspect_illumination` (`starbench/illumination.h`, `engine/src/illumination/`) measures how evenly
  an image is illuminated: a light frame, a flat, a flat-corrected image or a stack, read from the
  header by `read_illumination_header` (IMAGETYP naming a flat; a stack's keyword or HISTORY, below;
  the calibration HISTORY saying the frame was divided by a master flat, Starbench's, which names
  the file, or that of Siril or Seti Astro Suite Pro or CALSTAT holding F, which name none; else a
  light) unless the options name the situation.
- A stack is recognised only from what says so, each keyword with where it comes from:
  NCOMBINE above 1 (IRAF imcombine; Starbench's Integration and Drizzle Integration; Siril as an
  alias; Seti Astro Suite Pro), STACKCNT above 1 (Siril), NSTACK above 1 and STACKED = T (Seti
  Astro Suite Pro), SNAPSHOT above 1 (the published FITS keyword list of another implementation),
  IMAGETYP naming a stack or a master light (Seti Astro Suite Pro writes 'MASTER STACK'), and the
  HISTORY entries Starbench itself writes ("Starbench integrate_frames:", "Starbench
  drizzle_frames:", "Join Fields:", the last a mosaic).
- Whether the frames were divided by a flat
  is read from Starbench's calibration HISTORY, Siril's ("Calibrated with a master flat"), Seti
  Astro Suite Pro's ("Calibrated: ... flat division") or a CALSTAT containing F; most stacks say
  nothing, and the verdict says that it cannot be known (the stack is measured as it is, which is
  what its flat left, or the whole falloff if there was none).

## See also

- [Calibration](calibration.md), which divides by the flat, and [Masters](masters.md), which makes it
- [Gradient Removal](../processes/gradient_removal.md), for a slope of the sky
- [Sky background](../methods/sky-background.md) and
  [Background surfaces](../methods/background-surfaces.md)
