<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Measurement and Aberration Inspector

This page holds text moved from the former documentation and is not rewritten yet.

## When to use it

## In the program

<!-- MOVED FROM README.md 1451-1469 -->

Process › Information › Star Measurement measures the stars of the active image (or one pinned in
its image box) with a Moffat or Gaussian profile: how many were found, used and left out (saturated,
faint, crowded, at the edge, poor fits, hot pixels), and the median, mean and spread of FWHM, of the
half flux diameter, of the eccentricity and of the axis ratio. Widths chooses pixels (the default)
or arcseconds, which need a plate solution or the focal length and pixel size in the header; an
image without them keeps its widths in pixels, and the window says so. The Map page shows FWHM or
eccentricity over the field in bands between contour lines at round values, each line labelled, or
says that the field is flat within the scatter of the stars; the Stars page lists every star, shows
the profile of the one picked and centres the image on it, and copies or saves the list as CSV; the
Frames page measures image files one after the other and gives each a weight relative to the best,
to sort out frames with clouds or poor seeing.

Process › Information › Aberration Inspector shows the stars of the corners, the edges and the
centre side by side, 3 × 3 or 5 × 5 crops with the image window's display stretch, each labelled
with its median FWHM and eccentricity, and says what the stars tell: a tilted sensor (which side
is worse, and by how much), field curvature, two worse sides, stars elongated all the same way
(tracking) or along or across the radius (the spacing of a flattener or corrector), or that
nothing is notable. One frame in focus cannot tell on which side of the focus a part of the field
lies. New Image opens the mosaic as an image. Neither window changes the image.

<!-- MOVED FROM docs/architecture.md 14765-14838 -->

Process › Information › Star Measurement (`star_measurement_window.{h,cpp}`) and Aberration
Inspector (`aberration_inspector_window.{h,cpp}`) show what the stars of an image tell ("Star
measurement and aberrations" above) in floating tool windows, one of each at a time, opened by
`MainWindow::open_star_measurement_window` and `open_aberration_inspector_window`. Like Statistics
they are commands in the group Information, change nothing in the image and make no step. What
they share is in `star_field_window.{h,cpp}`:

- **The image and the profile.** The document's render, followed or pinned as in Statistics; the
  scale comes from the document's header. Profile is Moffat with beta fitted (the default),
  Moffat with beta 4, or Gaussian, kept in the settings.
- **Measuring.** A request (the image, the profile, the grid) is measured with
  `inspect_star_field` on the global thread pool; a change of the image, the options or the image
  followed makes a new request after a short pause, cancels the one running, and only a result of
  the newest request is shown (`set_computation` lets tests end measurements in the order they
  choose). While it measures, the figures stay, dimmed, and an indicator turns; every cell has
  the width of the widest value it can show, in a font of digits of one width.

Star Measurement shows the counts (stars found, used, saturated, faint, crowded, at the edge,
poor fits, rejected), the scale and where it comes from, and a row each for FWHM, FWHM along the
longest axis, half flux diameter, eccentricity, axis ratio and Moffat beta with median, mean,
deviation, lowest, highest and the median in the other unit. Widths chooses the unit of every
width the window shows (the three rows of widths, the map of FWHM, the widths of the stars, the
profile and the frames): Pixels (the default) or Arcseconds, kept in the settings
(`star_measurement/widths`). Arcseconds need the scale; an image without one keeps its widths in
pixels, labelled so, and the line of the scale says why. The labels carry the unit shown ("FWHM
(px)", "FWHM (″)"); the last column of the figures holds the median in the unit not shown and the
frames hold FWHM in both, the chosen one first, so that the layout does not change with the
choice. Copy and the CSV files give pixels and arcseconds in columns of their own (`FWHM`, `FWHM
arcsec`, `HFD`, `HFD arcsec`) whatever the choice. Its pages:

- **Map**: FWHM or eccentricity over the field (`field_map`), in bands between contour lines
  (`field_contours`), each band in the colour of `map_scale_colour` (the anchors of the viridis
  scale, which grows steadily in lightness) at the middle of its values. The lines lie at multiples
  of a step of 1, 2 or 5 times a power of ten, the smallest that gives at most fifteen over the
  range (six to fifteen then) and is not below the scatter of a value (`FieldMap::scatter`, the
  standard error of the median of the neighbours, from the spread of the stars about the map), so
  that no band is narrower than what a value of the map is known to. A map whose range is within
  6.5 times that scatter,
  which noise alone exceeds in fewer than one field in twenty, is flat: one band, no line, and the
  legend says "flat within the scatter, ± …" instead of "lines every …". Marching squares on a grid
  four times finer than the map's cells, sampled from `value_at`, find the lines (saddles by the
  mean of the corners); they are drawn as quadratic curves through the middles of their segments,
  light over a dark edge, and each carries its value in a box where it is clear of other lines, of
  the other labels and of the marked star, up to three on a long line. A title gives the median and
  deviation of the stars used. The legend shows the lowest and highest value; the star picked is
  marked.
- **Stars**: every star measured, sortable by each column (number, position, FWHM,
  eccentricity, angle, half flux diameter, beta, signal to noise, use); picking a row marks the
  star, draws its pixels by their distance from its centre against the fitted profile, and
  centres the image window on it (`star_picked`). Copy and Save as CSV take every row; the CSV
  starts with lines that name the image (name and file name, no folder), the profile and the
  scale.
- **Frames**: image files chosen in a dialog, measured one after the other on the pool with the
  profile chosen (load, `measure_stars`, `summarise_star_field`, `frame_star_weight`): per file
  the stars, used, median FWHM, in arcseconds, eccentricity, background, noise and the weight
  relative to the best file; a file that cannot be read says why. Stop cancels; Save as CSV.

Aberration Inspector shows the mosaic (`make_mosaic`) of 3 × 3 or 5 × 5 crops of 32 to 1024
pixels at a zoom of 1:4 to 4:1, made on the pool with the display stretch the image's window
shows (`ImageView::shown_display_stretch`, followed through `view_changed`), each crop labelled
with the median FWHM and eccentricity of the stars used inside it; a mosaic wider than 4096
pixels is not made, and the window says so. Beside it: the fitted FWHM at the centre and the
corners, the tilt with its error, share and direction, the curvature, two worse sides, the
shared and the radial elongation, and the verdict in sentences of its own (translated) built
from the findings, or why the field cannot be judged; a line below says that one frame cannot
tell on which side of the focus a part of the field lies. New Image opens the mosaic as a new
image (`open_made_image`).

`star_field_windows_test.cpp` checks the engine's figures in both windows, following and
pinning, the profiles, the scale from the header, the stars table with sorting, picking (and the
signal to the image window), copy and CSV, files measured and stopped, the mosaic with the
window's display stretch, the labels of 9 and 25 crops, the verdict of a tilted and a uniform
field, New Image, and with measurements the test ends: cells that keep their size and place for
the widest values, outdated results never shown, and a failure that says why.

## Method

## Star measurement and aberrations

<!-- MOVED FROM docs/architecture.md 5466-5473 -->

What the stars of one image tell about the image and the optics (`starbench/star_field.h`,
`engine/src/stars/star_field.cpp`): figures of their sizes and shapes, maps over the field,
figures per zone, an evaluation that tells a tilted sensor from field curvature, from the spacing
of a flattener or corrector and from tracking, and the mosaic of crops from a grid over the image.
Nothing here changes the image. The command line has it as `stars` and `aberration`, Python as
`inspect_stars` and `star_mosaic`, the MCP server as `inspect_stars`, and the program as Star
Measurement and Aberration Inspector (Process › Information), all with the same figures under the
same names.

<!-- MOVED FROM docs/architecture.md 5501-5515 -->

**Per star** the measurement gives, besides position, flux, FWHM (the geometric mean of the
axes), elongation and angle: `fwhm_major` and `fwhm_minor`, `eccentricity` sqrt(1 - (b/a)^2) of
the axes a >= b (0 for a round star; the eye hardly sees values below about 0.4), `hfd` (half flux
diameter of the fitted profile; for a Gaussian equal to its FWHM), `beta` (NaN for a Gaussian),
`residual` (the RMS of the fit's residual over the amplitude), `crowded` (another star within 2 x
the larger FWHM) and `edge` (the centre within 1.5 x FWHM + 2 pixels of the border).

**The stars used** (`summarise_star_field`). A star counts unless, in this order, it is
saturated, faint (signal to noise ratio below 10: its shape is mostly noise), crowded, at the
edge, or a poor fit: its residual, after the share the noise explains (1 / signal to noise) is
taken off in quadrature, is above 0.05 and above 3 x the median of the others (blends the
detection took for one star, stars on a nebula's structure, parts of extended objects). The
summary has the counts of each reason and, over the stars used, the count, median, mean,
deviation (1.4826 x MAD), lowest and highest of FWHM, FWHM along the longest axis, eccentricity,
axis ratio b/a, half flux diameter, beta and residual, with the background and the noise.

<!-- MOVED FROM docs/architecture.md 5533-5556; 5557-5558 segments 1, 3; 5559-5601 -->

**Zones and maps.** `grid_zones` divides the image into grid x grid equal zones (2 to 9), row by
row from the top left; `zone_figures` gives the stars used in each and their medians. `field_map`
gives FWHM or eccentricity at the centres of up to 64 cells along the longer side: each value is
the median of the k nearest stars used (k = n / 40, at least 9 and at most 60), so that single
outliers do not show; between the cell centres it is interpolated bilinearly.

**The evaluation** (`evaluate_star_field`). Positions are taken from the centre of the image in
units of half its diagonal, so the corners lie at distance 1. FWHM is fitted by

    FWHM = c + gx x + gy y + k r^2 + s1 (x^2 - y^2) + s2 (2 x y)

by iteratively reweighted least squares with Tukey's biweight (P. W. Holland and R. E. Welsch,
Communications in Statistics 6, 1977; tuning constant 4.685, scale 1.4826 x the median absolute
residual); the standard errors are those of the last weighted fit. The plane is the tilt: its size
is the difference between the best and the worst corner, 2 (|gx| xc + |gy| yc) with the corner
(xc, yc), and its direction atan2(gy, gx) where the stars grow. k is the curvature, the corners
less the centre. s1 and s2 give how much two opposite sides are worse than the other two
(astigmatism, pinched optics), 2 sqrt(s1^2 + s2^2) at the corners' distance, with its axis. The
elongation of each star is the vector e (cos 2 theta, sin 2 theta) with e = (a^2 - b^2) / (a^2 +
b^2), as weak lensing measures shapes (R. D. Blandford et al., MNRAS 251, 1991; G. M. Bernstein
and M. Jarvis, AJ 123, 2002): randomly oriented noise averages out, a shared direction or one that
follows the radius stays. The vectors are fitted, as robustly, by a shared part (tracking,
guiding, wind, flexure) and a part (x^2 - y^2, 2xy) t that points along the radius for t > 0 and
across it for t < 0 and grows as r^2 (the spacing of a flattener or corrector, off-axis
aberrations). The fit needs at least 20 stars and 3 in at least 7 of the 9 zones of
a 3 x 3 grid; otherwise `problem` says why and nothing is judged.

A finding needs both a size of at least 10 % of the median FWHM (an eccentricity of 0.4 for the
elongations, which the eye starts to see) and at least 3 standard errors; it is strong from 20 %
(an eccentricity of 0.55). Above 10 % the documentation of Siril calls the tilt of its tilt
inspection, the difference of the FWHM between the best and the worst corner, a problem
(Free-Astro Team, Siril 1.4.4 documentation, "Image Inspectors", section "Tilt", 2025,
https://siril.readthedocs.io/en/stable/Image-inspection.html); 20 %, twice that, is Starbench's
own limit of a strong finding. The fitted surface takes all
stars at once, gives the direction of a tilt and keeps tilt, curvature and two worse sides apart.
`verdict` says the findings in English sentences with their figures (the program builds its own
translated sentences from `findings`), or "Nothing notable: ...". One frame in focus cannot tell
on which side of the focus a part of the field lies: a worse corner may be focused before or
behind the sensor, so the evaluation names the side that is worse, not the direction to correct;
frames a little inside and outside focus, or a focus run per zone, tell.

**The mosaic** (`make_mosaic`, `mosaic_crops`): grid x grid crops (2 to 9) of `crop_size`
pixels (16 to 4096, at most the shorter side), evenly spaced at (W - crop_size) i / (grid - 1) so
the first and last touch the edges; each magnified by repeating pixels or reduced by the mean of
`reduce` x `reduce` pixels (NaN left out), 1 to 8, one of the two 1; `separation` pixels of
`separator` between them. The values are those the display shows (`display_values` with the
transfers given,
one per shown channel), so the mosaic of a linear image shows its stars.

**Pixel scale** (`find_pixel_scale`): from the astrometric solution of the header ("plate
solution"), else from the acquisition keywords as `approximate_pointing` reads them (focal length
and pixel size, or a scale keyword), with the keywords as its source.

**Accuracy** on the synthetic fields of the tests (1024 x 768 pixels, 900 stars, noise 0.002 on a
sky of 0.1, `tests/star_psf_support.h`): the FWHM of Gaussian stars within 1.5 % of the sampled
truth (the profile widened by the pixel's area, sqrt(F^2 + 8 ln 2 / 12)), of Moffat stars with
beta fitted within 2 % and beta within 15 %; round stars measure an eccentricity of about 0.27
from noise alone (an axis ratio of 0.96), so eccentricities below 0.3 mean round; a tilt within
12 % of its size and 8 degrees of its direction in four directions, curvature within 0.12 pixels,
a shared elongation within 3 degrees and 0.04 in eccentricity.

**Tests** (`tests/star_field_test.cpp`, the `cli.stars*` and `cli.aberration*` tests,
`python/tests/test_star_field.py`, and the windows' and the MCP tool's tests): Gaussian and Moffat
stars, round and elongated; a uniform field ("nothing notable"); tilts at 0, 90, 135 and -30
degrees; curvature, alone and with a tilt; shared, radial and tangential elongation; noise,
saturated stars, hot pixels, blended pairs and an extended object, none of them used; the frame
weight against the noise and the width; maps and zones; the mosaic; the pixel scale; identical
results for 1, 3 and all threads; and cancellation.

## Mathematics

## Edge cases, NaN and colour

## From the command line and Python

## Sources

## See also
